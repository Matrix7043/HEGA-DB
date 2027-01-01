#include <hegadb/plaintext_query_engine/Evaluate.h>
#include <hegadb/plaintext_query_engine/FilterOperator.h>
#include <hegadb/plaintext_query_engine/StatusMacros.h>

#include <cassert>
#include <cstddef>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace hegadb::plaintext {

namespace {

template<typename T>
inline constexpr bool alwaysFalse = false;

Status filterMaskExpr(Mask const& mask, Batch& batch)
{

    if (mask.size() != batch.sourceRows.size())
        return Status::invalidArgument("mask size and batch sourceRows size must be equal");

    std::size_t const totalSet = countSet(mask);
    if (totalSet == mask.size())
        return Status();

    Table result(batch.rows.name(), batch.rows.schema());

    std::vector<std::size_t> filteredRows;
    filteredRows.reserve(totalSet);

    for (std::size_t i = 0; i < batch.sourceRows.size(); i++) {
        if (mask[i]) {
            filteredRows.push_back(batch.sourceRows[i]);
            PQE_RETURN_IF_ERROR(result.appendRow(batch.rows.row(i)));
        }
    }

    batch.sourceRows = std::move(filteredRows);
    batch.rows = std::move(result);

    return Status();
}

Status filterMask(Mask const& mask, Batch& batch)
{

    Table result(batch.rows.name(), batch.rows.schema());

    std::vector<std::size_t> filteredRows;
    filteredRows.reserve(batch.sourceRows.size());

    for (std::size_t i = 0; i < batch.sourceRows.size(); i++) {
        if (batch.sourceRows[i] >= mask.size())
            return Status::invalidArgument("source row is past the end of the mask");
        if (mask[batch.sourceRows[i]]) {
            filteredRows.push_back(batch.sourceRows[i]);
            PQE_RETURN_IF_ERROR(result.appendRow(batch.rows.row(i)));
        }
    }

    batch.sourceRows = std::move(filteredRows);
    batch.rows = std::move(result);

    return Status();
}

}
FilterOperator::FilterOperator(std::unique_ptr<Operator> child, Expr predicate, ExecutionContext const& context)
    : child_(std::move(child))
    , filter_(std::move(predicate))
    , context_(context)
{
}

FilterOperator::FilterOperator(std::unique_ptr<Operator> child, Mask mask, ExecutionContext const& context)
    : child_(std::move(child))
    , filter_(std::move(mask))
    , context_(context)
{
}

Status FilterOperator::open()
{
    if (isOpen_)
        return Status::invalidArgument("filter operator cannot be opened twice");
    if (child_ == nullptr)
        return Status::invalidArgument("child cannot be nullptr for filter operator");

    PQE_RETURN_IF_ERROR(child_->open());
    isOpen_ = true;
    return Status();
}

Result<std::optional<Batch>> FilterOperator::next()
{
    if (!isOpen_)
        return Status::invalidArgument("cannot access method 'next()', try calling 'open()' first");
    PQE_RETURN_IF_ERROR(context_.deadline.check());

    while (true) {
        PQE_ASSIGN_OR_RETURN(auto next, child_->next());
        if (!next.has_value())
            return std::optional<Batch> { };

        Batch batch = std::move(*next);
        PQE_RETURN_IF_ERROR(std::visit(
            [&batch](auto const& filter) -> Status {
                using T = std::decay_t<decltype(filter)>;
                if constexpr (std::is_same_v<T, Expr>) {
                    PQE_ASSIGN_OR_RETURN(auto mask, evaluate(filter, batch.rows));
                    return filterMaskExpr(mask, batch);
                } else if constexpr (std::is_same_v<T, Mask>) {
                    return filterMask(filter, batch);
                } else {
                    static_assert(alwaysFalse<T>, "unknown filter type");
                }
            },
            filter_));

        if (!batch.sourceRows.empty())
            return std::optional<Batch> { std::move(batch) };
    }
}

Schema const& FilterOperator::outputSchema() const
{
    assert(child_ != nullptr && "child cannot be nullptr in filter operator");
    return child_->outputSchema();
}

void FilterOperator::close()
{
    if (!isOpen_)
        return;
    child_->close();
    isOpen_ = false;
}

}
