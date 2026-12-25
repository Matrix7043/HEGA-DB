#ifndef IN_MEMORY_CATALOG_H
#define IN_MEMORY_CATALOG_H

#include <memory>
#include <mutex>
#include <string>
#include <deque>
#include <vector>

#include "hegadb/catalog/Catalog.h"

namespace hegadb::catalog {

class InMemoryCatalog final : public Catalog {
public:
    explicit InMemoryCatalog(std::shared_ptr<CatalogSnapshot const> snapshot);

    SchemaVersion version() const override;

    TableSchema const* findTable(std::string const& name) const override;

    void replaceSnapshot(std::shared_ptr<CatalogSnapshot const> snapshot);

    void applyTableCreated(SchemaVersion version, TableSchema table);

    void applyTableDropped(SchemaVersion version, std::string const& name);

private:
    mutable std::mutex mutex_;
    std::shared_ptr<CatalogSnapshot const> snapshot_;
    std::deque<std::shared_ptr<CatalogSnapshot const>> retired_;
    void getit(std::shared_ptr<CatalogSnapshot const> snapshot);
};

} // namespace hegadb

#endif
