#include "hegadb/catalog/service/SampleTables.h"

namespace hegadb::catalog::service {

InitialTables sampleTables()
{
    using hegadb::types::DataType;

    TableSchema users("users",
        { ColumnSchema { .name = "id", .type = DataType::Integer, .nullable = false, .ordinal = 0 },
            ColumnSchema { .name = "name", .type = DataType::String, .nullable = false, .ordinal = 1 },
            ColumnSchema {
                .name = "active", .type = DataType::Boolean, .nullable = false, .ordinal = 2 } });

    TableSchema orders("orders",
        { ColumnSchema { .name = "id", .type = DataType::Integer, .nullable = false, .ordinal = 0 },
            ColumnSchema {
                .name = "user_id", .type = DataType::Integer, .nullable = false, .ordinal = 1 },
            ColumnSchema {
                .name = "amount", .type = DataType::Float, .nullable = false, .ordinal = 2 } });

    return { { users.name(), users }, { orders.name(), orders } };
}

}
