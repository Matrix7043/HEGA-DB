#include "hegadb/catalog/CatalogSnapshot.h"
#include "hegadb/catalog/TableSchema.h"
#include "hegadb/catalog/service/CatalogManager.h"
#include <absl/strings/internal/str_format/extension.h>
#include <hegadb/catalog/service/CatalogService.h>


namespace hegadb::catalog::service {

namespace {

std::shared_ptr<CatalogSnapshot const> createInitialCatalog()
{
    using hegadb::types::DataType;

    TableSchema users(
        "users",
        { ColumnSchema {
              .name = "id",
              .type = DataType::Integer,
              .nullable = false,
              .ordinal = 0 },
            ColumnSchema {
                .name = "name",
                .type = DataType::String,
                .nullable = false,
                .ordinal = 1 },
            ColumnSchema {
                .name = "active",
                .type = DataType::Boolean,
                .nullable = false,
                .ordinal = 2 } });

    TableSchema orders(
        "orders",
        { ColumnSchema {
              .name = "id",
              .type = DataType::Integer,
              .nullable = false,
              .ordinal = 0 },
            ColumnSchema {
                .name = "user_id",
                .type = DataType::Integer,
                .nullable = false,
                .ordinal = 1 },
            ColumnSchema {
                .name = "amount",
                .type = DataType::Float,
                .nullable = false,
                .ordinal = 2 } });

    std::unordered_map<std::string, TableSchema> tables;

    tables.emplace(users.name(), std::move(users));
    tables.emplace(orders.name(), std::move(orders));

    return std::make_shared<CatalogSnapshot>(
        1,
        std::move(tables));
}

std::shared_ptr<CatalogSnapshot const> loadOrSeed(CatalogPersistence& persistence)
{
    auto snapshot = persistence.load();

    if (!snapshot) {
        snapshot = createInitialCatalog();
        persistence.save(*snapshot);
    }

    return snapshot;
}


}

CatalogService::CatalogService(std::shared_ptr<CatalogPublisher> publisher)
    : catalog_(createInitialCatalog()), publisher_(std::move(publisher))
{
    if (publisher_) publisher_->reset(catalog_.snapshotPtr());
}

CatalogService::CatalogService(
    std::filesystem::path db_path,
    std::shared_ptr<CatalogPublisher> publisher)
    : persistence_(std::make_unique<CatalogPersistence>(std::move(db_path)))
    , catalog_(loadOrSeed(*persistence_)), publisher_(std::move(publisher))
{
    if (publisher_) publisher_->reset(catalog_.snapshotPtr());
}

CatalogSnapshot const& CatalogService::getCatalog() const
{
    return catalog_.snapshot();
}

std::shared_ptr<CatalogSnapshot const> CatalogService::snapshot() const
{
    return catalog_.snapshotPtr();
}

SchemaVersion CatalogService::getCatalogVersion() const
{
    return catalog_.version();
}

TableSchemaPtr CatalogService::getTable(std::string const& table_name) const
{
    return catalog_.findTable(table_name);
}

CatalogManager const& CatalogService::catalog() const { return catalog_; }

SchemaVersion CatalogService::createTable(TableSchema table)
{
    std::lock_guard<std::mutex> lock(write_mutex_);
    TableSchema table_copy = table;
    SchemaVersion version = catalog_.createTable(std::move(table));
    saveIfPersistent();
    if (publisher_) publisher_->publish({ version, TableCreatedEvent { std::move(table_copy) } }, catalog_.snapshotPtr());
    return version;
}

SchemaVersion CatalogService::dropTable(std::string const& table_name)
{
    std::lock_guard<std::mutex> lock(write_mutex_);
    auto version = catalog_.dropTable(table_name);
    saveIfPersistent();
    if (publisher_) publisher_->publish({ version, TableDroppedEvent { table_name } }, catalog_.snapshotPtr());
    return version;
}

void CatalogService::saveIfPersistent()
{
    if (persistence_) {
        persistence_->save(catalog_.snapshot());
    }
}

}
