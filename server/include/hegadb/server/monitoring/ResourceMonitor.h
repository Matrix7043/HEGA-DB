#ifndef HEGADB_SERVER_MONITORING_RESOURCE_MONITOR_H
#define HEGADB_SERVER_MONITORING_RESOURCE_MONITOR_H

#include <cstdint>

namespace hegadb::server::monitoring {

/**
 * @brief Point-in-time snapshot of process CPU, memory, I/O, and optional CUDA resources.
 */
struct ResourceSnapshot {
    std::uint64_t rss_bytes { 0 };
    std::uint64_t peak_rss_bytes { 0 };
    std::uint64_t user_cpu_us { 0 };
    std::uint64_t sys_cpu_us { 0 };
    std::uint64_t minor_faults { 0 };
    std::uint64_t major_faults { 0 };
    std::uint64_t voluntary_ctx_switches { 0 };
    std::uint64_t involuntary_ctx_switches { 0 };
    std::uint64_t io_read_bytes { 0 };
    std::uint64_t io_write_bytes { 0 };
    std::uint64_t threads { 0 };
    std::uint64_t open_fds { 0 };
    std::uint64_t pinned_pool_bytes { 0 };
    std::uint64_t cuda_free_bytes { 0 };
    std::uint64_t cuda_total_bytes { 0 };
    bool has_cuda { false };

    static ResourceSnapshot capture(bool include_process_counts = false);
};

/**
 * @brief Resource consumption delta between two ResourceSnapshot captures.
 */
struct ResourceDelta {
    double user_cpu_ms { 0.0 };
    double sys_cpu_ms { 0.0 };
    std::int64_t delta_rss_kb { 0 };
    std::uint64_t delta_minor_faults { 0 };
    std::uint64_t delta_major_faults { 0 };
    std::uint64_t delta_io_read_bytes { 0 };
    std::uint64_t delta_io_write_bytes { 0 };

    static ResourceDelta diff(
        ResourceSnapshot const& start,
        ResourceSnapshot const& end);
};

} // namespace hegadb::server::monitoring

#endif // HEGADB_SERVER_MONITORING_RESOURCE_MONITOR_H
