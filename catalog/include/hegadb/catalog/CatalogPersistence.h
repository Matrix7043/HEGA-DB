#ifndef CATALOG_PERSISTENCE_H
#define CATALOG_PERSISTENCE_H

#include "hegadb/catalog/CatalogSnapshot.h"

#include <filesystem>
#include <memory>

struct sqlite3;

namespace hegadb::catalog {

class CatalogPersistence {
public:
    explicit CatalogPersistence(std::filesystem::path db_path);
    ~CatalogPersistence();

    CatalogPersistence(CatalogPersistence const&) = delete;
    CatalogPersistence& operator=(CatalogPersistence const&) = delete;

    std::shared_ptr<CatalogSnapshot const> load();

    void save(CatalogSnapshot const& snapshot);

private:
    sqlite3* db_ = nullptr;
};

} // namespace hegadb::catalog

#endif // !CATALOG_PERSISTENCE_H