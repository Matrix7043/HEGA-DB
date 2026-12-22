#ifndef CATALOG_SERVICE_H
#define CATALOG_SERVICE_H

#include "hegadb/catalog/CatalogSnapshot.h"
#include "hegadb/catalog/TableSchema.h"
#include "hegadb/catalog/CatalogPersistence.h"
#include "hegadb/catalog/service/CatalogManager.h"
#include "hegadb/catalog/service/CatalogEventHub.h"

#include <filesystem>
#include <memory>
#include <mutex>

namespace hegadb::catalog::service {

class CatalogService {

public:
    CatalogService();

    explicit CatalogService(std::filesystem::path db_path);

    SchemaVersion getCatalogVersion() const;

    TableSchema const* getTable(std::string const& table_name) const;

    CatalogSnapshot const& getCatalog() const;

    CatalogManager const& catalog() const;

    SchemaVersion createTable(TableSchema table);

    CatalogEventHub& eventHub();

    SchemaVersion dropTable(std::string const& table_name);

private:
    void saveIfPersistent();

    std::unique_ptr<CatalogPersistence> persistence_;

    CatalogManager catalog_;
    
    CatalogEventHub hub_;
    
    std::mutex write_mutex_;
};

}

#endif // !CATALOG_SERVICE_H