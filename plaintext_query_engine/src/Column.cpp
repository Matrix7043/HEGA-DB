#include <hegadb/plaintext_query_engine/Column.h>

#include <cassert>

namespace hegadb::plaintext {

Column::Column(DataType type)
    : type_(type)
{
}

DataType Column::type() const noexcept
{
    return type_;
}

std::size_t Column::size() const noexcept
{
    return values_.size();
}

Status Column::append(Value const& value)
{
    if (auto t = typeOf(value); t != type_) {
        return Status::typeMismatch("expected: '" + toString(type_) + "' but received: '" + toString(t) + "'");
    }

    values_.push_back(value);
    return Status();
}

Value const& Column::at(std::size_t index) const
{
    assert(index < size() && "index must be less than the size");
    return values_[index];
}

std::vector<Value> const& Column::values() const
{
    return values_;
}

}
