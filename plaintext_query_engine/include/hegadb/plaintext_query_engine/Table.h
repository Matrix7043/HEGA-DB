#ifndef PLAINTEXT_QUERY_ENGINE_TABLE_H
#define PLAINTEXT_QUERY_ENGINE_TABLE_H

#include "hegadb/plaintext_query_engine/Column.h"
#include "hegadb/plaintext_query_engine/DataType.h"
#include "hegadb/plaintext_query_engine/Result.h"
#include "hegadb/plaintext_query_engine/Schema.h"
#include "hegadb/plaintext_query_engine/Status.h"
#include "hegadb/plaintext_query_engine/Value.h"

#include <cassert>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace hegadb::plaintext {

using Row = std::vector<Value>;

class Table {

public:
    Table(std::string name, Schema schema);
    std::string const& name() const noexcept;
    Schema const& schema() const noexcept;
    std::size_t rowCount() const;
    Status appendRow(Row const& row);
    Result<Column const*> column(std::string const& name) const;
    Row row(std::size_t idx) const;

private:
    // returns the first column's index who's type doesn't match or nullopt
    std::optional<std::size_t> typeMismatch(Row const& row) const
    {
        assert(row.size() == columns_.size() && "wrong arity");
        for (std::size_t i = 0; i < row.size(); i++) {
            if (auto t = typeOf(row[i]); t == DataType::Null ? !columns_[i].nullable() : t != columns_[i].type()) {
                return i;
            }
        }
        return std::nullopt;
    }

    std::string name_;
    Schema schema_;
    std::vector<Column> columns_;
};

}

#endif // !PLAINTEXT_QUERY_ENGINE_TABLE_H
