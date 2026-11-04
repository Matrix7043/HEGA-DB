#pragma once

#include <hegadb/server/metrics/ServerMetrics.h>
#include <functional>
#include <shared_mutex>

namespace hegadb::server::metrics {

class ServerMetricsRegistry {
public:
    static ServerMetricsRegistry& instance();

    // Takes exclusive write lock. Applies mutator atomically.
    void update(std::function<void(ServerMetrics&)> mutator);

    // Takes shared read lock. Returns a value copy.
    ServerMetrics snapshot() const;

    // Called by SystemMetricsPoller on its background thread.
    // Reads /proc/meminfo and /proc/stat (Linux). Updates
    // used_memory_bytes, available_memory_bytes, cpu_utilization_pct,
    // and last_update_ns.
    void pollSystemMetrics();

private:
    ServerMetricsRegistry() = default;
    ServerMetricsRegistry(ServerMetricsRegistry const&) = delete;
    ServerMetricsRegistry& operator=(ServerMetricsRegistry const&) = delete;

    mutable std::shared_mutex mutex_;
    ServerMetrics metrics_;
};

} // namespace hegadb::server::metrics
