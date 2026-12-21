#ifndef PLAINTEXT_QUERY_ENGINE_COLUMN_H
#define PLAINTEXT_QUERY_ENGINE_COLUMN_H

#include "hegadb/plaintext_query_engine/DataType.h"
#include "hegadb/plaintext_query_engine/Status.h"
#include "hegadb/plaintext_query_engine/Value.h"

#include <cstddef>
#include <vector>

namespace hegadb::plaintext {

class Column {

public:
    explicit Column(DataType type, bool nullable = true);
    DataType type() const noexcept;
    std::size_t size() const noexcept;
    bool nullable() const noexcept;
    Status append(Value const& value);
    Value const& at(std::size_t index) const;
    std::vector<Value> const& values() const;

private:
    DataType type_;
    bool nullable_;
    std::vector<Value> values_;
};

}

#endif // !PLAINTEXT_QUERY_ENGINE_COLUMN_H
