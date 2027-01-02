#ifndef CATALOG_SERVICE_H
#define CATALOG_SERVICE_H

#include "hegadb/catalog/CatalogSnapshot.h"
#include "hegadb/catalog/TableSchema.h"
#include "hegadb/catalog/CatalogPersistence.h"
#include "hegadb/catalog/service/CatalogManager.h"
#include "hegadb/catalog/EventPorts.h"

#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

namespace hegadb::catalog::service {

// Tables a new catalog starts with. Ignored when a database already exists.
using InitialTables = std::unordered_map<std::string, TableSchema>;

class CatalogService {

public:
    // publisher is optional: without one, no events are emitted.
    explicit CatalogService(
        std::shared_ptr<CatalogPublisher> publisher = nullptr, InitialTables initial_tables = { });

    explicit CatalogService(
        std::filesystem::path db_path,
        std::shared_ptr<CatalogPublisher> publisher = nullptr,
        InitialTables initial_tables = { });

    SchemaVersion getCatalogVersion() const;

    TableSchemaPtr getTable(std::string const& table_name) const;

    CatalogSnapshot const& getCatalog() const;

    // Owning view of the catalog, safe to read while tables change.
    std::shared_ptr<CatalogSnapshot const> snapshot() const;

    CatalogManager const& catalog() const;

    SchemaVersion createTable(TableSchema table);

    SchemaVersion dropTable(std::string const& table_name);

private:
    void saveIfPersistent();

    std::unique_ptr<CatalogPersistence> persistence_;

    CatalogManager catalog_;
    
    std::shared_ptr<CatalogPublisher> publisher_;
    
    std::mutex write_mutex_;
};

}

#endif // !CATALOG_SERVICE_H