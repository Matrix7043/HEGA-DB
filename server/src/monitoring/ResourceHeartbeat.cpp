#include <hegadb/logging/Logger.h>
#include <hegadb/server/monitoring/ResourceHeartbeat.h>
#include <hegadb/server/monitoring/ResourceMonitor.h>

#include <iomanip>
#include <sstream>

namespace hegadb::server::monitoring {

ResourceHeartbeat::ResourceHeartbeat(std::chrono::seconds interval)
    : interval_(interval)
{
}

ResourceHeartbeat::~ResourceHeartbeat()
{
    stop();
}

void ResourceHeartbeat::start()
{
    if (interval_.count() <= 0 || worker_.joinable()) {
        return;
    }
    worker_ = std::jthread([this](std::stop_token st) { run(st); });
}

void ResourceHeartbeat::stop()
{
    if (worker_.joinable()) {
        worker_.request_stop();
        cv_.notify_all();
        worker_.join();
    }
}

void ResourceHeartbeat::run(std::stop_token stop_token)
{
    auto prev_time = std::chrono::steady_clock::now();
    auto prev_snap = ResourceSnapshot::capture(true);

    while (!stop_token.stop_requested()) {
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait_for(lock, stop_token, interval_, [&] {
                return stop_token.stop_requested();
            });
        }
        if (stop_token.stop_requested()) {
            break;
        }

        auto const now = std::chrono::steady_clock::now();
        auto const snap = ResourceSnapshot::capture(true);
        auto const delta = ResourceDelta::diff(prev_snap, snap);

        double const wall_ms = std::chrono::duration<double, std::milli>(now - prev_time).count();
        double const cpu_pct = wall_ms > 0.0
            ? ((delta.user_cpu_ms + delta.sys_cpu_ms) / wall_ms) * 100.0
            : 0.0;

        double const rss_mb = static_cast<double>(snap.rss_bytes) / (1024.0 * 1024.0);
        double const peak_rss_mb = static_cast<double>(snap.peak_rss_bytes) / (1024.0 * 1024.0);
        double const pinned_mb = static_cast<double>(snap.pinned_pool_bytes) / (1024.0 * 1024.0);

        std::ostringstream oss;
        oss << std::fixed << std::setprecision(2);
        oss << "event=resource_heartbeat"
            << " cpu_pct=" << cpu_pct
            << " rss_mb=" << rss_mb
            << " peak_rss_mb=" << peak_rss_mb
            << " pinned_pool_mb=" << pinned_mb
            << " threads=" << snap.threads
            << " fds=" << snap.open_fds
            << " io_read_kb=" << (delta.delta_io_read_bytes / 1024ULL)
            << " io_write_kb=" << (delta.delta_io_write_bytes / 1024ULL)
            << " minor_faults=" << delta.delta_minor_faults
            << " major_faults=" << delta.delta_major_faults;

        if (snap.has_cuda) {
            double const cuda_used_mb = static_cast<double>(snap.cuda_total_bytes - snap.cuda_free_bytes) / (1024.0 * 1024.0);
            double const cuda_total_mb = static_cast<double>(snap.cuda_total_bytes) / (1024.0 * 1024.0);
            oss << " cuda_used_mb=" << cuda_used_mb
                << " cuda_total_mb=" << cuda_total_mb;
        }

        hegadb::logging::info("{}", oss.str());

        prev_time = now;
        prev_snap = snap;
    }
}

} // namespace hegadb::server::monitoring
