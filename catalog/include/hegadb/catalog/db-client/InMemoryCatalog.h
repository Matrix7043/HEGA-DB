#ifndef IN_MEMORY_CATALOG_H
#define IN_MEMORY_CATALOG_H

#include <memory>
#include <mutex>
#include <string>

#include "hegadb/catalog/Catalog.h"

namespace hegadb::catalog {

class InMemoryCatalog final : public Catalog {
public:
    explicit InMemoryCatalog(std::shared_ptr<CatalogSnapshot const> snapshot);

    SchemaVersion version() const override;

    TableSchemaPtr findTable(std::string const& name) const override;

    void replaceSnapshot(std::shared_ptr<CatalogSnapshot const> snapshot);

    void applyTableCreated(SchemaVersion version, TableSchema table);

    void applyTableDropped(SchemaVersion version, std::string const& name);

private:
    std::shared_ptr<CatalogSnapshot const> current() const;

    // Publishes a changed copy of the tables, ignoring versions already applied.
    template<typename Change>
    void applyChange(SchemaVersion version, Change change);

    mutable std::mutex mutex_;
    std::shared_ptr<CatalogSnapshot const> snapshot_;
};

} // namespace hegadb

#endif
