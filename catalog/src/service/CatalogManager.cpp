#include "hegadb/catalog/service/CatalogManager.h"
#include "hegadb/catalog/CatalogSnapshot.h"
#include "hegadb/catalog/TableSchema.h"
#include <memory>
#include <stdexcept>
#include <utility>

namespace hegadb::catalog {

CatalogManager::CatalogManager(
    std::shared_ptr<CatalogSnapshot const> initial_snapshot)
    : snapshot_(std::move(initial_snapshot))
{
    if (!snapshot_) {
        throw std::invalid_argument("CatalogManager requires a valid catalog snapshot");
    }
}

SchemaVersion CatalogManager::version() const { return snapshotPtr()->version(); }

TableSchemaPtr CatalogManager::findTable(std::string const& name) const
{
    return shareTable(snapshotPtr(), name);
}

SchemaVersion CatalogManager::createTable(TableSchema table)
{
    std::lock_guard<std::mutex> lock(mutex_);
    auto name = table.name();

    if (snapshot_->findTable(name) != nullptr) {
        throw std::logic_error("Table already exists: " + name);
    }

    auto tables = snapshot_->tables();
    tables.emplace(std::move(name), std::move(table));
    return commit(std::move(tables));
}

SchemaVersion CatalogManager::dropTable(std::string const& name)
{
    std::lock_guard<std::mutex> lock(mutex_);

    if (snapshot_->findTable(name) == nullptr) {
        throw std::logic_error("Table does not exist: " + name);
    }

    auto tables = snapshot_->tables();
    tables.erase(name);
    return commit(std::move(tables));
}

SchemaVersion CatalogManager::commit(std::unordered_map<std::string, TableSchema> tables)
{
    snapshot_ = std::make_shared<CatalogSnapshot const>(snapshot_->version() + 1, std::move(tables));
    return snapshot_->version();
}

CatalogSnapshot const& CatalogManager::snapshot() const { return *snapshot_; }

std::shared_ptr<CatalogSnapshot const> CatalogManager::snapshotPtr() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return snapshot_;
}

}
