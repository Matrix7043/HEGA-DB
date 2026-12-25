#include "hegadb/catalog/db-client/InMemoryCatalog.h"

#include <stdexcept>
#include <utility>
//rem
#include <vector>

namespace hegadb::catalog {

InMemoryCatalog::InMemoryCatalog(
    std::shared_ptr<CatalogSnapshot const> snapshot)
    : snapshot_(std::move(snapshot))
{

    if (!snapshot_) {
        throw std::invalid_argument(
            "InMemoryCatalog requires a valid catalog snapshot");
    }
}

SchemaVersion InMemoryCatalog::version() const { 
    std::lock_guard<std::mutex> lock(mutex_);
    return snapshot_->version(); }

TableSchema const* InMemoryCatalog::findTable(std::string const& name) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return snapshot_->findTable(name);
}

void InMemoryCatalog::replaceSnapshot(std::shared_ptr<CatalogSnapshot const> snapshot)
{
    std::lock_guard<std::mutex> lock(mutex_);
    snapshot_ = std::move(snapshot);
}

void InMemoryCatalog::applyTableCreated(SchemaVersion version, TableSchema table)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (version <= snapshot_->version()) return;

    auto tables = snapshot_->tables();
    auto name = table.name();
    tables.insert_or_assign(std::move(name), std::move(table));
    getit(std::make_shared<CatalogSnapshot const>(version, std::move(tables)));
}

void InMemoryCatalog::applyTableDropped(SchemaVersion version, std::string const& name)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (version <= snapshot_->version()) return;

    auto tables = snapshot_->tables();
    tables.erase(name);
    getit(std::make_shared<CatalogSnapshot const>(version, std::move(tables)));
}

void InMemoryCatalog::getit(std::shared_ptr<CatalogSnapshot const> snapshot)
{
    retired_.push_back(std::move(snapshot_));
    if (retired_.size() > 8) retired_.pop_front();
    snapshot_ = std::move(snapshot);
}

} // namespace hegadb
