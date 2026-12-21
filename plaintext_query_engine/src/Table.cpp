#include <hegadb/plaintext_query_engine/Table.h>

#include <cassert>
#include <cstddef>
#include <string>
#include <utility>

namespace hegadb::plaintext {

Table::Table(std::string name, Schema schema)
    : name_(std::move(name))
    , schema_(std::move(schema))
{
    for (std::size_t i = 0; i < schema_.size(); i++) {
        columns_.push_back(Column(schema_.column(i).type, schema_.column(i).nullable));
    }
}

std::string const& Table::name() const noexcept
{
    return name_;
}

Schema const& Table::schema() const noexcept
{
    return schema_;
}

std::size_t Table::rowCount() const
{
    return columns_.empty() ? 0 : columns_.front().size();
}

Status Table::appendRow(Row const& row)
{
    if (columns_.empty())
        return Status::invalidArgument("a table without columns can't hold rows");
    if (row.size() != columns_.size())
        return Status::invalidArgument("wrong arity");
    if (auto s = typeMismatch(row); s.has_value())
        return Status::typeMismatch("'column " + schema_.column(s.value()).name + "' type mismatch. expected '" + toString(columns_[s.value()].type()) + "'");

    for (std::size_t i = 0; i < row.size(); i++) {
        auto const status = columns_[i].append(row[i]);
        assert(status.ok() && "column type mismatch");
    }
    return Status();
}

Row Table::row(std::size_t idx) const
{

    Row result;
    result.reserve(schema_.size());
    for (std::size_t i = 0; i < schema_.size(); i++) {
        result.push_back(columns_[i].at(idx));
    }
    return result;
}

Result<Column const*> Table::column(std::string const& name) const
{
    auto idx = schema_.indexOf(name);
    if (!idx.has_value())
        return Status::notFound("'" + name + "' column does not exist");
    return &columns_[idx.value()];
}

}
