#include "hegadb/plaintext_query_engine/Value.h"
#include <hegadb/plaintext_query_engine/HashJoinOperator.h>

#include <hegadb/plaintext_query_engine/DataType.h>
#include <hegadb/plaintext_query_engine/StatusMacros.h>

#include <cstddef>
#include <format>
#include <numeric>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace hegadb::plaintext {

namespace {

Result<DataType> validateColumn(JoinInput const& joinInput)
{

    Schema const& schema = joinInput.child->outputSchema();

    auto KeyColIdx = schema.indexOf(joinInput.key);

    if (!KeyColIdx.has_value())
        return Status::notFound(std::format("join key column '{}' not found in table '{}'", joinInput.key, joinInput.table));

    return schema.column(KeyColIdx.value()).type;
}

// Asking the clock for every row would cost more than building a short row.
constexpr std::size_t kRowsPerDeadlineCheck = 1024;

}

HashJoinOperator::HashJoinOperator(JoinInput build, JoinInput probe, ExecutionContext const& context)
    : build_(std::move(build))
    , probe_(std::move(probe))
    , context_(context)
    , buildMemory_(context.budget)
    , outputMemory_(context.budget)
{
}

// Drains the build child, which is already open, into buildTable_.
Status HashJoinOperator::readBuildSide()
{
    buildTable_ = Table("join", build_.child->outputSchema());
    while (true) {
        PQE_ASSIGN_OR_RETURN(auto batch, build_.child->next());
        if (!batch.has_value())
            return Status();
        PQE_RETURN_IF_ERROR(buildMemory_.grow(estimatedBytes(batch->rows)));
        for (std::size_t r = 0; r < batch->rows.rowCount(); r++)
            PQE_RETURN_IF_ERROR(buildTable_.appendRow(batch->rows.row(r)));
    }
}

void HashJoinOperator::releaseBuildSide()
{
    buildTable_ = Table("join", Schema());
    hashTable_.clear();
    buildMemory_.release();
}

// One probe batch can match far more rows than it has, so time and memory are
// checked per output row, not per batch. Reserves first, then allocates.
Status HashJoinOperator::appendOutputRow(Table& result, Row const& row)
{
    if (result.rowCount() % kRowsPerDeadlineCheck == 0)
        PQE_RETURN_IF_ERROR(context_.deadline.check());
    PQE_RETURN_IF_ERROR(outputMemory_.grow(estimatedBytes(row)));
    return result.appendRow(row);
}

Status HashJoinOperator::buildHashTable()
{
    PQE_ASSIGN_OR_RETURN(auto keyCol, buildTable_.column(build_.key));
    hashTable_.reserve(keyCol->size());

    for (std::size_t r = 0; r < keyCol->size(); r++) {
        auto const& key = keyCol->at(r);
        if (isNull(key))
            continue;
        hashTable_[key].push_back(r);
    }

    return Status();
}

Status HashJoinOperator::buildSchema()
{
    Schema const& buildSchema = build_.child->outputSchema();
    Schema const& probeSchema = probe_.child->outputSchema();

    for (std::size_t c = 0; c < buildSchema.size(); c++) {
        auto const& colDef = buildSchema.column(c);
        PQE_RETURN_IF_ERROR(schema_.addColumn(ColumnDef { .name = build_.table + "." + colDef.name, .type = colDef.type, .nullable = colDef.nullable }));
    }

    for (std::size_t c = 0; c < probeSchema.size(); c++) {
        auto const& colDef = probeSchema.column(c);
        PQE_RETURN_IF_ERROR(schema_.addColumn(ColumnDef { .name = probe_.table + "." + colDef.name, .type = colDef.type, .nullable = colDef.nullable }));
    }

    return Status();
}

Status HashJoinOperator::open()
{
    if (isOpen_)
        return Status::invalidArgument("HashJoinOperator cannot be opened twice");
    if (build_.child == nullptr)
        return Status::invalidArgument("build of HashJoinOperator cannot be nullptr");
    if (probe_.child == nullptr)
        return Status::invalidArgument("probe of HashJoinOperator cannot be nullptr");
    if (build_.table.empty() || probe_.table.empty())
        return Status::invalidArgument("build/probe table cannot be an empty string in HashJoinOperator");
    if (build_.key.empty() || probe_.key.empty())
        return Status::invalidArgument("build/probe key cannot be an empty string in HashJoinOperator");

    schema_ = Schema();
    hashTable_.clear();
    joinRowsOffset_ = 0;

    // From here on, a failure must undo what open() has done so far: a parent
    // doesn't close a child whose open() failed.
    PQE_RETURN_IF_ERROR(build_.child->open());
    if (Status status = probe_.child->open(); !status.ok()) {
        build_.child->close();
        return status;
    }
    if (Status status = prepare(); !status.ok()) {
        build_.child->close();
        probe_.child->close();
        releaseBuildSide();
        return status;
    }

    isOpen_ = true;
    return Status();
}

// Everything after both children are open, in order: what the schemas alone
// can reject comes before any build row is read.
Status HashJoinOperator::prepare()
{
    PQE_RETURN_IF_ERROR(buildSchema());

    PQE_ASSIGN_OR_RETURN(auto buildKeyColType, validateColumn(build_));
    PQE_ASSIGN_OR_RETURN(auto probeKeyColType, validateColumn(probe_));
    if (buildKeyColType != probeKeyColType || buildKeyColType == DataType::Float)
        return Status::typeMismatch("join key must have the same type and must not be of type 'Float' in HashJoinOperator");

    PQE_RETURN_IF_ERROR(readBuildSide());
    return buildHashTable();
}

Result<std::optional<Batch>> HashJoinOperator::next()
{
    if (!isOpen_)
        return Status::invalidArgument("cannot call method 'next()' in HashJoinOperator, try calling 'open()' first");

    PQE_RETURN_IF_ERROR(context_.deadline.check());
    outputMemory_.release();
    Table result { "join", schema_ };

    while (true) {

        PQE_ASSIGN_OR_RETURN(auto batchO, probe_.child->next());

        if (!batchO.has_value()) {
            return std::optional<Batch> { };
        }

        auto batch = std::move(batchO.value());

        auto const& probeTable = batch.rows;

        PQE_ASSIGN_OR_RETURN(auto const* probeKeyCol, probeTable.column(probe_.key));

        for (std::size_t r = 0; r < probeKeyCol->size(); r++) {

            auto const& probeKey = probeKeyCol->at(r);
            if (isNull(probeKey))
                continue;
            auto const match = hashTable_.find(probeKey);
            if (match == hashTable_.end())
                continue;
            Row probeRow = probeTable.row(r);

            for (auto buildRowKey : match->second) {

                Row row { buildTable_.row(buildRowKey) };
                row.reserve(schema_.size());

                row.insert(row.end(),
                    probeRow.begin(),
                    probeRow.end());
                PQE_RETURN_IF_ERROR(appendOutputRow(result, row));
            }
        }

        if (result.rowCount() != 0) {
            std::vector<std::size_t> sourceRows(result.rowCount());
            std::iota(sourceRows.begin(), sourceRows.end(), joinRowsOffset_);
            joinRowsOffset_ += result.rowCount();
            batch.rows = std::move(result);
            batch.sourceRows = std::move(sourceRows);
            return std::optional<Batch> { std::move(batch) };
        }
    }
}

Schema const& HashJoinOperator::outputSchema() const
{
    return schema_;
}

void HashJoinOperator::close()
{
    if (!isOpen_)
        return;
    build_.child->close();
    probe_.child->close();
    releaseBuildSide();
    outputMemory_.release();
    joinRowsOffset_ = 0;
    isOpen_ = false;
}

}
