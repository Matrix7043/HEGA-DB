#include "hegadb/plaintext_query_engine/Status.h"
#include <hegadb/plaintext_query_engine/Schema.h>

#include <cassert>
#include <optional>

namespace hegadb::plaintext {

Status Schema::addColumn(ColumnDef const& column)
{
    if (column.name.empty())
        return Status::invalidArgument("column name must not be empty");

    if (indexOf(column.name))
        return Status::alreadyExists("column '" + column.name + "' already exists");

    if (column.type == DataType::Null) {
        return Status::invalidArgument("column '" + column.name + "' cannot have type as null");
    }

    columns_.push_back(column);
    return Status(); // defaults to Ok
}

std::optional<std::size_t> Schema::indexOf(std::string const& name) const
{
    std::size_t index = 0;
    for (auto const& column : columns_) {
        if (name == column.name)
            return index;
        ++index;
    }
    return std::nullopt;
}

std::size_t Schema::size() const noexcept
{
    return columns_.size();
}

ColumnDef const& Schema::column(std::size_t index) const
{
    assert(index < size() && "index must be less than size of the schema");

    return columns_[index];
}

}
