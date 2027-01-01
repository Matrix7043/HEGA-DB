#include <hegadb/plaintext_query_engine/DataType.h>
#include <hegadb/plaintext_query_engine/Schema.h>
#include <hegadb/plaintext_query_engine/StatusMacros.h>
#include <hegadb/plaintext_query_engine/Value.h>
#include <hegadb/plaintext_query_engine/service/RequestMapper.h>

#include <cstddef>
#include <string>
#include <utility>
#include <variant>

namespace hegadb::plaintext::service {

namespace {

using transport::EngineColumn;
using transport::EngineDataType;
using transport::EngineRequest;
using transport::EngineResultBatch;
using transport::EngineRow;
using transport::EngineStatus;
using transport::EngineStatusCode;
using transport::EngineTable;
using transport::EngineValue;

// ---------------------------------------------------------------------------
// Request -> engine
// ---------------------------------------------------------------------------

Result<DataType> toDataType(EngineColumn const& column)
{
    switch (column.type) {
    case EngineDataType::Integer:
        return DataType::Integer;
    case EngineDataType::Float:
        return DataType::Float;
    case EngineDataType::String:
        return DataType::String;
    case EngineDataType::Boolean:
        return DataType::Boolean;
    case EngineDataType::Unspecified:
        break;
    }
    return Status::invalidArgument("column '" + column.name + "' has no type");
}

Result<Schema> toSchema(EngineTable const& source)
{
    Schema schema;
    for (EngineColumn const& column : source.columns) {
        PQE_ASSIGN_OR_RETURN(DataType const type, toDataType(column));
        PQE_RETURN_IF_ERROR(schema.addColumn({ column.name, type, column.nullable }));
    }
    return schema;
}

Result<Row> toRow(EngineRow const& source, std::string const& tableName)
{
    Row row;
    row.reserve(source.size());
    for (EngineValue const& value : source) {
        if (!value.valid) {
            row.emplace_back(); // Value {} is NULL
            continue;
        }
        if (std::holds_alternative<std::monostate>(value.data)) {
            return Status::invalidArgument("table '" + tableName + "' has a valid value without data");
        }
        row.push_back(std::visit([](auto const& data) { return Value { data }; }, value.data));
    }
    return row;
}

Result<Table> toTable(EngineTable const& source)
{
    PQE_ASSIGN_OR_RETURN(Schema schema, toSchema(source));
    Table table(source.name, std::move(schema));
    for (EngineRow const& sourceRow : source.rows) {
        PQE_ASSIGN_OR_RETURN(Row const row, toRow(sourceRow, source.name));
        PQE_RETURN_IF_ERROR(table.appendRow(row));
    }
    return table;
}

Status checkInputLimits(EngineRequest const& request, Limits const& limits)
{
    std::size_t rows = 0;
    for (EngineTable const& table : request.tables) {
        rows += table.rows.size();
    }
    if (rows > limits.maxInputRows) {
        return Status::resourceExhausted("the request has " + std::to_string(rows)
            + " input rows, the limit is " + std::to_string(limits.maxInputRows));
    }
    std::size_t const bytes = inputBytes(request);
    if (bytes > limits.maxInputBytes) {
        return Status::resourceExhausted("the request has " + std::to_string(bytes)
            + " input bytes, the limit is " + std::to_string(limits.maxInputBytes));
    }
    return Status();
}

// ---------------------------------------------------------------------------
// Engine -> result
// ---------------------------------------------------------------------------

EngineDataType toEngineDataType(DataType type)
{
    switch (type) {
    case DataType::Integer:
        return EngineDataType::Integer;
    case DataType::Float:
        return EngineDataType::Float;
    case DataType::String:
        return EngineDataType::String;
    case DataType::Boolean:
        return EngineDataType::Boolean;
    case DataType::Null: // never the type of a column
        break;
    }
    return EngineDataType::Unspecified;
}

EngineValue toEngineValue(Value const& value)
{
    EngineValue result;
    result.valid = !isNull(value);
    std::visit([&result](auto const& data) { result.data = data; }, value);
    return result;
}

EngineStatusCode toEngineStatusCode(StatusCode code)
{
    switch (code) {
    case StatusCode::Ok:
        return EngineStatusCode::Ok;
    case StatusCode::InvalidArgument:
        return EngineStatusCode::InvalidArgument;
    case StatusCode::NotFound:
        return EngineStatusCode::NotFound;
    case StatusCode::AlreadyExists:
        return EngineStatusCode::AlreadyExists;
    case StatusCode::TypeMismatch:
        return EngineStatusCode::TypeMismatch;
    case StatusCode::ResourceExhausted:
        return EngineStatusCode::ResourceExhausted;
    case StatusCode::DeadlineExceeded:
        return EngineStatusCode::DeadlineExceeded;
    case StatusCode::Internal:
        break;
    }
    return EngineStatusCode::Internal;
}

}

std::size_t inputBytes(EngineRequest const& request)
{
    std::size_t bytes = 0;
    for (EngineTable const& table : request.tables) {
        for (EngineRow const& row : table.rows) {
            for (EngineValue const& value : row) {
                bytes += sizeof(Value);
                auto const* const text = std::get_if<std::string>(&value.data);
                if (value.valid && text != nullptr) { // otherwise it becomes NULL
                    bytes += text->size();
                }
            }
        }
    }
    for (transport::EngineMask const& mask : request.masks) {
        bytes += mask.flags.size();
    }
    return bytes;
}

Result<Plan> toPlan(EngineRequest const& request, Limits const& limits)
{
    // First, so an oversized request is refused before any row is copied.
    PQE_RETURN_IF_ERROR(checkInputLimits(request, limits));

    Plan plan;
    plan.batchSize = limits.batchSize;
    plan.projection = request.projection;

    for (EngineTable const& source : request.tables) {
        if (plan.tables.contains(source.name)) {
            return Status::alreadyExists("table '" + source.name + "' is in the request twice");
        }
        PQE_ASSIGN_OR_RETURN(Table table, toTable(source));
        plan.tables.emplace(source.name, std::move(table));
    }

    for (transport::EngineMask const& mask : request.masks) {
        bool const inserted = plan.masks.emplace(mask.table, mask.flags).second;
        if (!inserted) {
            return Status::alreadyExists("the mask of table '" + mask.table + "' is in the request twice");
        }
    }

    if (request.join.has_value()) {
        transport::EngineJoin const& join = request.join.value();
        plan.join = JoinSpec { join.leftTable, join.leftColumn, join.rightTable, join.rightColumn };
    }

    return plan;
}

EngineResultBatch toBatch(Table const& table, std::string const& requestId)
{
    EngineResultBatch batch;
    batch.requestId = requestId;

    for (std::size_t i = 0; i < table.schema().size(); ++i) {
        ColumnDef const& column = table.schema().column(i);
        batch.columns.push_back({ column.name, toEngineDataType(column.type), column.nullable });
    }

    batch.rows.reserve(table.rowCount());
    for (std::size_t i = 0; i < table.rowCount(); ++i) {
        EngineRow row;
        row.reserve(table.schema().size());
        for (Value const& value : table.row(i)) {
            row.push_back(toEngineValue(value));
        }
        batch.rows.push_back(std::move(row));
    }
    return batch;
}

EngineStatus toEngineStatus(Status const& status)
{
    return { toEngineStatusCode(status.code()), status.message() };
}

}
