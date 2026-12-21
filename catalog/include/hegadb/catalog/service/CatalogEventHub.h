#ifndef HEGADB_CATALOG_EVENT_HUB_H
#define HEGADB_CATALOG_EVENT_HUB_H

#include "hegadb/catalog/CatalogSnapshot.h"
#include "hegadb/catalog/TableSchema.h"

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <variant>

namespace hegadb::catalog::service {

struct SnapshotEvent {
    std::shared_ptr<CatalogSnapshot const> snapshot;
};

struct TableCreatedEvent {
    TableSchema table;
};

struct TableDroppedEvent {
    std::string table_name;
};

struct CatalogEvent {
    SchemaVersion version;
    std::variant<SnapshotEvent, TableCreatedEvent, TableDroppedEvent> payload;
};

class CatalogEventHub {
public:

    explicit CatalogEventHub(
        std::shared_ptr<CatalogSnapshot const> initial_snapshot,
        std::size_t max_log_size = 128);

    void publishTableCreated(
        TableSchema table,
        std::shared_ptr<CatalogSnapshot const> new_snapshot);

    void publishTableDropped(
        std::string table_name,
        std::shared_ptr<CatalogSnapshot const> new_snapshot);

    std::optional<CatalogEvent> waitForNext(
        SchemaVersion last_sent,
        std::chrono::milliseconds timeout);

    void shutdown();
    bool isStopped() const;

private:
    void appendEvent(
        CatalogEvent event,
        std::shared_ptr<CatalogSnapshot const> new_snapshot);

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::shared_ptr<CatalogSnapshot const> snapshot_;
    std::deque<CatalogEvent> log_;
    std::size_t max_log_size_;      
    bool stopped_ = false;
};

} // namespace hegadb::catalog::service

#endif // HEGADB_CATALOG_EVENT_HUB_H