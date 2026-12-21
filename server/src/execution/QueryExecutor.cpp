#include <hegadb/crypto/OpenFHECiphertext.h>
#include <hegadb/logging/Logger.h>
#include <hegadb/server/execution/ExecutionContext.h>
#include <hegadb/server/execution/ExecutionEngine.h>
#include <hegadb/server/execution/QueryExecutor.h>
#include <hegadb/server/monitoring/ScopedMonitor.h>
#include <hegadb/server/planner/QueryPlanner.h>
#include <hegadb/transport/types/CatalogTypes.h>
#include <chrono>
#include <stdexcept>
#include <unordered_map>

namespace hegadb::server {

namespace {

class DelegatingCatalog : public catalog::Catalog {
public:
    explicit DelegatingCatalog(std::shared_ptr<catalog::Catalog const> base)
        : base_(std::move(base))
    {
    }

    catalog::SchemaVersion version() const override
    {
        return base_ ? base_->version() : 1;
    }

    catalog::TableSchema const* findTable(std::string const& name) const override
    {
        auto it = dynamic_tables_.find(name);
        if (it != dynamic_tables_.end()) {
            return &it->second;
        }
        return base_ ? base_->findTable(name) : nullptr;
    }

    void addTable(catalog::TableSchema table)
    {
        dynamic_tables_.insert_or_assign(table.name(), std::move(table));
    }

private:
    std::shared_ptr<catalog::Catalog const> base_;
    std::unordered_map<std::string, catalog::TableSchema> dynamic_tables_;
};

} // namespace

QueryExecutor::QueryExecutor(
    std::shared_ptr<catalog::Catalog const> catalog,
    std::shared_ptr<storage::StorageManager> storage,
    std::shared_ptr<crypto::OpenFHEContext> crypto_context,
    std::shared_ptr<transport::CatalogMutationClientTransport> catalog_mutation)
    : catalog_(std::make_shared<DelegatingCatalog>(std::move(catalog)))
    , storage_(std::move(storage))
    , crypto_context_(std::move(crypto_context))
    , catalog_mutation_(std::move(catalog_mutation))
{
}

execution::ExecutionResult QueryExecutor::executeCreateTable(
    protocol::CreateTableStatement const& stmt)
{
    monitoring::ScopedMonitor monitor("query.create_table", {}, spdlog::level::info, true);
    monitor.field("table", stmt.table())
        .field("columns", stmt.columns_size());
    hegadb::logging::info("[EXECUTOR] Executing CREATE TABLE '{}'", stmt.table());

    std::vector<catalog::ColumnSchema> columns;
    columns.reserve(stmt.columns_size());
    for (int i = 0; i < stmt.columns_size(); ++i) {
        auto const& c = stmt.columns(i);
        types::DataType dt = types::DataType::Integer;
        switch (c.data_type()) {
        case protocol::DATA_TYPE_INTEGER:
            dt = types::DataType::Integer;
            break;
        case protocol::DATA_TYPE_FLOAT:
            dt = types::DataType::Float;
            break;
        case protocol::DATA_TYPE_STRING:
            dt = types::DataType::String;
            break;
        case protocol::DATA_TYPE_BOOLEAN:
            dt = types::DataType::Boolean;
            break;
        default:
            break;
        }
        columns.push_back(catalog::ColumnSchema {
            .name = c.name(),
            .type = dt,
            .nullable = c.nullable(),
            .ordinal = static_cast<std::size_t>(i) });
    }

    catalog::TableSchema schema(stmt.table(), std::move(columns));

    if (!storage_ || !storage_->createTable(schema)) {
        monitor.setStatus("ERROR");
        hegadb::logging::warn("[EXECUTOR] StorageManager does not support createTable for '{}'", stmt.table());
        throw std::runtime_error(
            "CREATE TABLE '" + stmt.table()
            + "' is not implemented on this server");
    }

    if (catalog_mutation_) {
        transport::CatalogTable cat_table;
        cat_table.name = stmt.table();
        for (int i = 0; i < stmt.columns_size(); ++i) {
            auto const& c = stmt.columns(i);
            std::string dt_str = "INTEGER";
            switch (c.data_type()) {
            case protocol::DATA_TYPE_INTEGER:
                dt_str = "INTEGER";
                break;
            case protocol::DATA_TYPE_FLOAT:
                dt_str = "FLOAT";
                break;
            case protocol::DATA_TYPE_STRING:
                dt_str = "STRING";
                break;
            case protocol::DATA_TYPE_BOOLEAN:
                dt_str = "BOOLEAN";
                break;
            default:
                break;
            }
            cat_table.columns.push_back(transport::CatalogColumn {
                .name = c.name(),
                .data_type = dt_str,
                .nullable = c.nullable(),
                .ordinal = static_cast<uint64_t>(i) });
        }
        try {
            monitoring::ScopedMonitor cat_mon("catalog.create_table", {}, spdlog::level::debug, false);
            cat_mon.field("table", stmt.table());
            catalog_mutation_->createTable(std::move(cat_table));
            hegadb::logging::info("[EXECUTOR] Table '{}' registered with catalog microservice", stmt.table());
        } catch (std::exception const& e) {
            hegadb::logging::warn("[EXECUTOR] Catalog mutation RPC warning: {}", e.what());
        }
    }

    updateLocalCatalog(schema);
    hegadb::logging::info("[EXECUTOR] CREATE TABLE '{}' completed successfully", stmt.table());

    execution::ExecutionResult result;
    result.setResultMode(protocol::RESULT_MODE_ROWS_AND_MASK);
    return result;
}

execution::ExecutionResult QueryExecutor::executeInsert(
    protocol::InsertStatement const& stmt,
    protocol::ExecuteQuery const& request)
{
    std::string const req_id = request.has_request_id() ? request.request_id().value() : "";
    monitoring::ScopedMonitor monitor("query.insert", req_id, spdlog::level::info, true);
    monitor.field("table", stmt.table())
        .field("rows", stmt.rows_size() > 0 ? stmt.rows_size() : 1);
    hegadb::logging::info("[EXECUTOR] Executing INSERT into table '{}'", stmt.table());

    if (!storage_ || !catalog_) {
        monitor.setStatus("ERROR");
        hegadb::logging::warn("[EXECUTOR] StorageManager does not support insert for '{}'", stmt.table());
        throw std::runtime_error("INSERT INTO '" + stmt.table() + "' is not implemented on this server");
    }

    auto const* table_schema = catalog_->findTable(stmt.table());
    if (!table_schema) {
        hegadb::logging::error("[EXECUTOR] INSERT error: table '{}' not found", stmt.table());
        throw std::runtime_error("Table not found: " + stmt.table());
    }

    // Determine target columns
    std::vector<std::string> target_columns;
    if (stmt.columns_size() > 0) {
        for (int i = 0; i < stmt.columns_size(); ++i) {
            target_columns.push_back(stmt.columns(i));
        }
    } else {
        for (auto const& col : table_schema->columns()) {
            target_columns.push_back(col.name);
        }
    }

    // Map parameters
    std::unordered_map<uint32_t, std::string> param_ciphertexts;
    for (auto const& p : request.parameters()) {
        param_ciphertexts[p.index()] = p.ciphertext();
    }

    int const num_rows = stmt.rows_size();
    if (num_rows == 0) {
        // Fallback for single-row insert without explicit rows message
        std::unordered_map<std::string, crypto::OpenFHECiphertext> column_values;

        for (size_t i = 0; i < target_columns.size(); ++i) {
            auto const& col_name = target_columns[i];
            auto const* col_def = table_schema->findColumn(col_name);
            if (!col_def) {
                hegadb::logging::error("[EXECUTOR] Column '{}' not found in table '{}'", col_name, stmt.table());
                throw std::runtime_error("Column not found in table '" + stmt.table() + "': " + col_name);
            }

            uint32_t param_idx = static_cast<uint32_t>(i);
            auto it = param_ciphertexts.find(param_idx);
            if (it == param_ciphertexts.end()) {
                hegadb::logging::error("[EXECUTOR] Missing parameter at index {} for column '{}'", param_idx, col_name);
                throw std::runtime_error("Missing parameter at index " + std::to_string(param_idx));
            }

            auto ct = crypto::OpenFHECiphertext::deserialize(it->second);
            column_values.emplace(col_name, std::move(ct));
        }

        bool success = storage_->appendRow(stmt.table(), column_values, crypto_context_);
        if (!success) {
            hegadb::logging::error("[EXECUTOR] Failed to append row into table '{}'", stmt.table());
            throw std::runtime_error("INSERT INTO '" + stmt.table() + "' is not implemented on this server");
        }
    } else {
        // Multi-row or single-row with explicit rows()
        for (int r = 0; r < num_rows; ++r) {
            auto const& row = stmt.rows(r);
            std::unordered_map<std::string, crypto::OpenFHECiphertext> column_values;

            for (size_t i = 0; i < target_columns.size(); ++i) {
                auto const& col_name = target_columns[i];
                auto const* col_def = table_schema->findColumn(col_name);
                if (!col_def) {
                    hegadb::logging::error("[EXECUTOR] Column '{}' not found in table '{}'", col_name, stmt.table());
                    throw std::runtime_error("Column not found in table '" + stmt.table() + "': " + col_name);
                }

                if (static_cast<int>(i) >= row.values_size()) {
                    hegadb::logging::error("[EXECUTOR] Row {} has fewer values than columns", r);
                    throw std::runtime_error("Row has fewer values than columns");
                }

                auto const& cell = row.values(static_cast<int>(i));
                if (cell.has_parameter_ref()) {
                    uint32_t param_idx = cell.parameter_ref().parameter_index();
                    auto it = param_ciphertexts.find(param_idx);
                    if (it == param_ciphertexts.end()) {
                        hegadb::logging::error("[EXECUTOR] Missing parameter at index {} for column '{}'", param_idx, col_name);
                        throw std::runtime_error("Missing parameter at index " + std::to_string(param_idx));
                    }

                    auto ct = crypto::OpenFHECiphertext::deserialize(it->second);
                    column_values.emplace(col_name, std::move(ct));
                } else if (cell.has_null_value()) {
                    if (!col_def->nullable) {
                        hegadb::logging::error("[EXECUTOR] Column '{}' is not nullable", col_name);
                        throw std::runtime_error("Cannot insert NULL into non-nullable column: " + col_name);
                    }
                }
            }

            bool success = storage_->appendRow(stmt.table(), column_values, crypto_context_);
            if (!success) {
                hegadb::logging::error("[EXECUTOR] Failed to append row into table '{}'", stmt.table());
                throw std::runtime_error("INSERT INTO '" + stmt.table() + "' is not implemented on this server");
            }
        }
    }

    hegadb::logging::info("[EXECUTOR] INSERT into table '{}' completed successfully ({} row(s) appended)",
        stmt.table(), num_rows > 0 ? num_rows : 1);

    execution::ExecutionResult result;
    result.setResultMode(protocol::RESULT_MODE_ROWS_AND_MASK);
    return result;
}

void QueryExecutor::updateLocalCatalog(catalog::TableSchema const& schema)
{
    auto* delegating = const_cast<DelegatingCatalog*>(
        dynamic_cast<DelegatingCatalog const*>(catalog_.get()));
    if (delegating) {
        delegating->addTable(schema);
    }
}

execution::ExecutionResult QueryExecutor::execute(
    protocol::ExecuteQuery const& request)
{

    // Validate request
    if (!request.has_statement()) {
        throw std::runtime_error("Request contains no statement");
    }

    auto const& stmt = request.statement();

    if (stmt.has_create_table_statement()) {
        return executeCreateTable(stmt.create_table_statement());
    }

    if (stmt.has_insert_statement()) {
        return executeInsert(stmt.insert_statement(), request);
    }

    if (stmt.has_drop_table_statement()) {
        throw std::runtime_error(
            "DROP TABLE '" + stmt.drop_table_statement().table()
            + "' is not implemented on this server");
    }

    if (!stmt.has_select_statement()) {
        throw std::runtime_error("Unsupported statement type");
    }

    auto const& select_stmt = stmt.select_statement();

    // Determine result mode
    auto result_mode = (request.result_mode() == protocol::RESULT_MODE_UNSPECIFIED)
        ? protocol::RESULT_MODE_ROWS_AND_MASK
        : request.result_mode();

    // Create execution context
    execution::ExecutionContext context(
        catalog_,
        storage_,
        crypto_context_,
        result_mode);

    context.setRequestId(request.request_id().value());

    // Bind parameters
    for (auto const& param : request.parameters()) {
        context.getParameters().addParameter(
            param.index(),
            param.ciphertext());
    }

    // Plan query
    auto const& req_id = context.getRequestId();
    planner::QueryPlanner planner(catalog_);
    execution::ExecutionPlan plan = [&]() {
        monitoring::ScopedMonitor plan_mon("query.plan", req_id, spdlog::level::info, false);
        return planner.plan(select_stmt);
    }();

    // Execute plan
    execution::ExecutionEngine engine;
    monitoring::ScopedMonitor exec_mon("query.execute", req_id, spdlog::level::info, true);
    auto result = engine.execute(plan, context);
    exec_mon.field("batches", result.getBatches().size());
    return result;
}

} // namespace hegadb::server
