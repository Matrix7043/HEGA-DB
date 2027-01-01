#include <hegadb/plaintext_query_engine/ProjectionOperator.h>
#include <hegadb/plaintext_query_engine/Schema.h>
#include <hegadb/plaintext_query_engine/Status.h>
#include <hegadb/plaintext_query_engine/StatusMacros.h>

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace hegadb::plaintext {

ProjectionOperator::ProjectionOperator(std::unique_ptr<Operator> child, std::vector<std::string> columns, ExecutionContext const& context)
    : child_(std::move(child))
    , columns_(std::move(columns))
    , context_(context)
{
}

Status ProjectionOperator::open()
{
    if (isOpen_)
        return Status::invalidArgument("projection operator cannot be opened twice");
    if (child_ == nullptr)
        return Status::invalidArgument("child cannot be nullptr for projection operator");
    if (columns_.empty())
        return Status::invalidArgument("projection list is empty");

    bool const wildcard = columns_.size() == 1 && columns_.front() == "*";
    if (!wildcard && std::ranges::find(columns_, "*") != columns_.end())
        return Status::invalidArgument("'*' cannot be used with other columns");

    schema_ = Schema();
    isWildcard_ = wildcard;

    PQE_RETURN_IF_ERROR(child_->open());

    if (Status status = resolveColumns(); !status.ok()) {
        child_->close();
        return status;
    }

    isOpen_ = true;
    return Status();
}

Status ProjectionOperator::resolveColumns()
{
    if (isWildcard_)
        return Status();
    Schema const& childSchema = child_->outputSchema();
    for (auto const& name : columns_) {
        auto idx = childSchema.indexOf(name);
        if (!idx.has_value())
            return Status::notFound(std::format("column '{}' not found", name));
        PQE_RETURN_IF_ERROR(schema_.addColumn(childSchema.column(*idx)));
    }
    return Status();
}

Schema const& ProjectionOperator::outputSchema() const
{
    if (isWildcard_) {
        assert(child_ != nullptr && "child of projection cannot be nullptr");
        return child_->outputSchema();
    }
    return schema_;
}

Result<std::optional<Batch>> ProjectionOperator::next()
{
    if (!isOpen_) {
        return Status::invalidArgument("cannot access method 'next()', try calling 'open()' first");
    }
    PQE_RETURN_IF_ERROR(context_.deadline.check());
    PQE_ASSIGN_OR_RETURN(auto batchR, child_->next());
    if (batchR.has_value()) {

        auto batch = std::move(*batchR);

        if (isWildcard_) {
            return std::optional<Batch> { std::move(batch) };
        }

        Table result { batch.rows.name(), schema_ };

        Row row;
        row.reserve(schema_.size());

        std::vector<Column const*> cols;
        cols.reserve(schema_.size());

        for (std::size_t c = 0; c < schema_.size(); c++) {
            PQE_ASSIGN_OR_RETURN(auto value, batch.rows.column(schema_.column(c).name));
            cols.push_back(value);
        }

        for (std::size_t r = 0; r < batch.sourceRows.size(); r++) {
            row.clear();
            for (auto const* col : cols) {
                row.push_back(col->at(r));
            }
            PQE_RETURN_IF_ERROR(result.appendRow(row));
        }

        batch.rows = std::move(result);
        return std::optional<Batch> { std::move(batch) };

    } else {
        return std::optional<Batch> { };
    }
}

void ProjectionOperator::close()
{
    if (!isOpen_)
        return;
    child_->close();
    isOpen_ = false;
}

}
