#include "hegadb/plaintext_query_engine/Schema.h"
#include "hegadb/plaintext_query_engine/Status.h"
#include "hegadb/plaintext_query_engine/Table.h"
#include <hegadb/plaintext_query_engine/DataType.h>
#include <hegadb/plaintext_query_engine/Execute.h>
#include <hegadb/plaintext_query_engine/HashJoinOperator.h>
#include <hegadb/plaintext_query_engine/StatusMacros.h>

#include <cassert>
#include <cstddef>
#include <format>
#include <optional>
#include <unordered_map>
#include <utility>

namespace hegadb::plaintext {

namespace {

Result<DataType> validateColumn(JoinInput const& joinInput)
{

    auto schema = joinInput.child->outputSchema();

    auto KeyColIdx = schema.indexOf(joinInput.key);

    if (!KeyColIdx.has_value())
        return Status::notFound(std::format("join key column '{}' not found in table '{}'", joinInput.key, joinInput.table));

    return schema.column(KeyColIdx.value()).type;
}

}

HashJoinOperator::HashJoinOperator(JoinInput build, JoinInput probe)
    : build_(std::move(build))
    , probe_(std::move(probe))
{
}

Status HashJoinOperator::buildHashTable()
{
    PQE_ASSIGN_OR_RETURN(auto keyCol, buildTable_.column(build_.key));
    hashTable_.reserve(keyCol->size());

    for (std::size_t r = 0; r < keyCol->size(); r++) {
        hashTable_[keyCol->at(r)].push_back(r);
    }

    return Status();
}

Status HashJoinOperator::buildSchema()
{
    auto buildSchema = build_.child->outputSchema();
    auto probeSchema = probe_.child->outputSchema();

    for (std::size_t c = 0; c < buildSchema.size(); c++) {
        auto const& colDef = buildSchema.column(c);
        PQE_RETURN_IF_ERROR(schema_.addColumn(ColumnDef { .name = build_.table + "." + colDef.name, .type = colDef.type }));
    }

    for (std::size_t c = 0; c < probeSchema.size(); c++) {
        auto const& colDef = probeSchema.column(c);
        PQE_RETURN_IF_ERROR(schema_.addColumn(ColumnDef { .name = probe_.table + "." + colDef.name, .type = colDef.type }));
    }

    return Status();
}

Status HashJoinOperator::open()
{
    if (build_.child == nullptr)
        return Status::invalidArgument("child of HashJoinOperator cannot be nullptr");
    if (probe_.child == nullptr)
        return Status::invalidArgument("child of HashJoinOperator cannot be nullptr");

    if (build_.key == probe_.key && build_.table == probe_.table)
        return Status::alreadyExists("cannot perform self join on a singular key");

    schema_ = Schema();

    PQE_ASSIGN_OR_RETURN(auto buildKeyColType, validateColumn(build_));
    PQE_ASSIGN_OR_RETURN(auto probeKeyColType, validateColumn(probe_));

    if (buildKeyColType != probeKeyColType || ((buildKeyColType == probeKeyColType) && buildKeyColType == DataType::Float))
        return Status::typeMismatch("join key must have the same type and must not be of type 'Float'");

    PQE_ASSIGN_OR_RETURN(buildTable_, execute(*build_.child));

    PQE_RETURN_IF_ERROR(buildHashTable());

    PQE_RETURN_IF_ERROR(buildSchema());

    return Status();
}

Result<std::optional<Batch>> HashJoinOperator::next()
{
    return std::optional<Batch> { };
}

Schema const& HashJoinOperator::outputSchema() const
{
    return schema_;
}

void HashJoinOperator::close()
{
    return;
}

}
