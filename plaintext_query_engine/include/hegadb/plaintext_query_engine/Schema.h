#ifndef PLAINTEXT_QUERY_ENGINE_SCHEMA_H
#define PLAINTEXT_QUERY_ENGINE_SCHEMA_H

#include "hegadb/plaintext_query_engine/DataType.h"
#include "hegadb/plaintext_query_engine/Status.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace hegadb::plaintext {

struct ColumnDef {
    std::string name;
    DataType type;
    bool nullable { true };
};

class Schema {
public:
    Schema() = default;
    Status addColumn(ColumnDef const& column);
    std::optional<std::size_t> indexOf(std::string const& name) const;
    std::size_t size() const noexcept;
    ColumnDef const& column(std::size_t index) const;

private:
    std::vector<ColumnDef> columns_ { };
};

}

#endif // !PLAINTEXT_QUERY_ENGINE_SCHEMA_H
