#include "hegadb/catalog/db-client/InMemoryCatalog.h"

#include <stdexcept>
#include <utility>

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

SchemaVersion InMemoryCatalog::version() const { return current()->version(); }

TableSchemaPtr InMemoryCatalog::findTable(std::string const& name) const
{
    return shareTable(current(), name);
}

void InMemoryCatalog::replaceSnapshot(std::shared_ptr<CatalogSnapshot const> snapshot)
{
    std::lock_guard<std::mutex> lock(mutex_);
    snapshot_ = std::move(snapshot);
}

void InMemoryCatalog::applyTableCreated(SchemaVersion version, TableSchema table)
{
    applyChange(version, [&table](auto& tables) {
        auto name = table.name();
        tables.insert_or_assign(std::move(name), std::move(table));
    });
}

void InMemoryCatalog::applyTableDropped(SchemaVersion version, std::string const& name)
{
    applyChange(version, [&name](auto& tables) { tables.erase(name); });
}

std::shared_ptr<CatalogSnapshot const> InMemoryCatalog::current() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return snapshot_;
}

template<typename Change>
void InMemoryCatalog::applyChange(SchemaVersion version, Change change)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (version <= snapshot_->version())
        return;

    auto tables = snapshot_->tables();
    change(tables);
    snapshot_ = std::make_shared<CatalogSnapshot const>(version, std::move(tables));
}

} // namespace hegadb
