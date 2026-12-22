#include "hegadb/catalog/service/CatalogEventHub.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace hegadb::catalog::service{
    CatalogEventHub::CatalogEventHub(
        std::shared_ptr<CatalogSnapshot const> init_snapshot, std::size_t max_lsize) : 
        snapshot_(init_snapshot), max_log_size_(max_lsize) 
        { 
            if(!snapshot_){
                throw std::invalid_argument("Invalid initial snapshot");
            }
        }

    void CatalogEventHub::publishTableCreated(
        TableSchema table,
        std::shared_ptr<CatalogSnapshot const> new_snapshot)
        {
            SchemaVersion version = new_snapshot->version();
            appendEvent(
                {
                    .version = version,
                    .payload = TableCreatedEvent{std::move(table)}
                }, std::move(new_snapshot));
        }

    void CatalogEventHub::publishTableDropped(
        std::string table_name, 
        std::shared_ptr<CatalogSnapshot const> new_snapshot)
        {
            SchemaVersion version = new_snapshot->version();
            appendEvent(
                {
                    .version = version,
                    .payload = TableDroppedEvent{std::move(table_name)}
                }, std::move(new_snapshot));
        }

    void CatalogEventHub::appendEvent(
        CatalogEvent event,
        std::shared_ptr<CatalogSnapshot const> new_snapshot)
        {
            {
                std::lock_guard<std::mutex> lock(mutex_);
                snapshot_ = std::move(new_snapshot);
                log_.push_back(std::move(event));

                while (log_.size() > max_log_size_) {
                    log_.pop_front();
                }
            }

        cv_.notify_all();
        }

    std::optional<CatalogEvent> CatalogEventHub::waitForNext(
        SchemaVersion last_sent,
        std::chrono::milliseconds timeout)
    {
        std::unique_lock<std::mutex> lock(mutex_);

        cv_.wait_for(lock, timeout, [&] {
            return stopped_ || snapshot_->version() > last_sent;
        });

        if (stopped_ || snapshot_->version() <= last_sent) {
            return std::nullopt;
        }

        SchemaVersion wanted = last_sent + 1;
        auto it = std::find_if(log_.begin(), log_.end(), [wanted](CatalogEvent const& ev) {
            return ev.version == wanted;
        });

        if (it != log_.end()) {
            return *it;
        }

        return CatalogEvent {
            .version = snapshot_->version(),
            .payload = SnapshotEvent { .snapshot = snapshot_ }
        };
    }

    void CatalogEventHub::shutdown()
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopped_ = true;
        }
        cv_.notify_all();
    }

    bool CatalogEventHub::isStopped() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return stopped_;
    }
}