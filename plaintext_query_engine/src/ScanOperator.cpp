#include <hegadb/plaintext_query_engine/ScanOperator.h>
#include <hegadb/plaintext_query_engine/StatusMacros.h>

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>
namespace hegadb::plaintext {

ScanOperator::ScanOperator(Table const& table, std::size_t batchSize, ExecutionContext const& context)
    : table_(table)
    , batchSize_(batchSize)
    , context_(context)
{
}

Status ScanOperator::open()
{
    if (isOpen_) {
        return Status::invalidArgument("scan operator cannot be opened twice");
    }
    if (batchSize_ == 0)
        return Status::invalidArgument("BatchSize cannot be 0");
    isOpen_ = true;
    return Status();
}

Result<std::optional<Batch>> ScanOperator::next()
{
    if (!isOpen_)
        return Status::invalidArgument("cannot access method 'next()' with operator not being open, consider calling 'open()' first");
    PQE_RETURN_IF_ERROR(context_.deadline.check());

    if (scanOffset_ >= table_.rowCount())
        return std::optional<Batch> { };

    Table result(table_.name(), table_.schema());

    std::size_t limit { std::min(scanOffset_ + batchSize_, table_.rowCount()) };

    std::vector<std::size_t> sourceRows;
    sourceRows.reserve(limit - scanOffset_);

    for (; scanOffset_ < limit; scanOffset_++) {
        PQE_RETURN_IF_ERROR(result.appendRow(table_.row(scanOffset_)));
        sourceRows.push_back(scanOffset_);
    }

    return std::optional<Batch> { Batch { .rows = std::move(result), .sourceRows = std::move(sourceRows) } };
}

Schema const& ScanOperator::outputSchema() const
{
    return table_.schema();
}

void ScanOperator::close()
{
    if (!isOpen_)
        return;
    isOpen_ = false;
    scanOffset_ = 0;
}

}
