#pragma once

#include "hegadb/catalog/TableSchema.h"

#include <string>
#include <utility>

namespace hegadb::test {

// A minimal valid table: one integer "id" column.
inline catalog::TableSchema idTable(std::string name)
{
    return catalog::TableSchema(std::move(name),
        { catalog::ColumnSchema {
            .name = "id", .type = types::DataType::Integer, .nullable = false, .ordinal = 0 } });
}

}
