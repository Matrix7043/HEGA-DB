#ifndef CATALOG_H
#define CATALOG_H

#include <memory>
#include <string>

#include "CatalogSnapshot.h"

namespace hegadb::catalog {

// Owns the snapshot it points into, so it stays valid after the catalog changes.
using TableSchemaPtr = std::shared_ptr<TableSchema const>;

// Shares ownership of the snapshot with the returned table. Null if not found.
inline TableSchemaPtr shareTable(
    std::shared_ptr<CatalogSnapshot const> const& snapshot, std::string const& name)
{
    auto const* table = snapshot->findTable(name);
    if (!table)
        return nullptr;
    return { snapshot, table };
}

class Catalog {
public:
    virtual ~Catalog() = default;
    virtual SchemaVersion version() const = 0;
    virtual TableSchemaPtr findTable(std::string const& name) const = 0;
};

} // namespace hegadb

#endif // !CATALOG_H
