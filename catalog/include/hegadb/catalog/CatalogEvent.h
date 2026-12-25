#pragma once
#include "hegadb/catalog/CatalogSnapshot.h"
#include <memory>
#include <string>
#include <variant>

namespace hegadb::catalog {
struct SnapshotEvent { std::shared_ptr<CatalogSnapshot const> snapshot; };
struct TableCreatedEvent { TableSchema table; };
struct TableDroppedEvent { std::string table_name; };
struct CatalogEvent {
    SchemaVersion version;
    std::variant<SnapshotEvent, TableCreatedEvent, TableDroppedEvent> payload;
};
}
