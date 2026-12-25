#pragma once
#include "hegadb/catalog/EventPorts.h"
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <mutex>

namespace hegadb::catalog::service {
class CatalogEventHub final : public CatalogPublisher, public CatalogFeed {
public:
    explicit CatalogEventHub(std::size_t max_log_size = 128);
    void reset(std::shared_ptr<CatalogSnapshot const> initial) override;
    void publish(CatalogEvent event, std::shared_ptr<CatalogSnapshot const> current) override;
    std::optional<CatalogEvent> waitForNext(SchemaVersion after, std::chrono::milliseconds timeout) override;
    bool isStopped() const override;
    void shutdown();
private:
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::shared_ptr<CatalogSnapshot const> snapshot_;
    std::deque<CatalogEvent> log_;
    std::size_t max_log_size_;
    bool stopped_ = false;
};
}
