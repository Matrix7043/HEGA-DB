#include "hegadb/catalog/service/CatalogEventHub.h"
#include <algorithm>
#include <utility>

namespace hegadb::catalog::service {
CatalogEventHub::CatalogEventHub(std::size_t max_log_size) : max_log_size_(max_log_size) {}

void CatalogEventHub::reset(std::shared_ptr<CatalogSnapshot const> initial)
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        snapshot_ = std::move(initial);
        log_.clear();
    }
    cv_.notify_all();
}

void CatalogEventHub::publish(CatalogEvent event, std::shared_ptr<CatalogSnapshot const> current)
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        snapshot_ = std::move(current);
        log_.push_back(std::move(event));
        while (log_.size() > max_log_size_) log_.pop_front();
    }
    cv_.notify_all();
}

std::optional<CatalogEvent> CatalogEventHub::waitForNext(SchemaVersion after, std::chrono::milliseconds timeout)
{
    std::unique_lock<std::mutex> lock(mutex_);
    auto const newer = [&] { return snapshot_ && snapshot_->version() > after; };
    cv_.wait_for(lock, timeout, [&] { return stopped_ || newer(); });
    if (stopped_ || !newer()) return std::nullopt;

    auto it = std::find_if(log_.begin(), log_.end(),
        [&](CatalogEvent const& e) { return e.version == after + 1; });
    if (it != log_.end()) return *it;
    return CatalogEvent { snapshot_->version(), SnapshotEvent { snapshot_ } };
}

bool CatalogEventHub::isStopped() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return stopped_;
}

void CatalogEventHub::shutdown()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopped_ = true;
    }
    cv_.notify_all();
}
}
