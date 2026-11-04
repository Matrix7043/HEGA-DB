#pragma once

#include <cstdint>
#include <chrono>

namespace hegadb::server::metrics {

struct ServerMetrics {
    // Query throughput
    uint32_t active_query_count         = 0;
    uint64_t total_queries_executed     = 0;
    uint64_t total_queries_failed       = 0;

    // Latency — exponential moving average (alpha = 0.2 over last queries)
    double   avg_query_latency_ms       = 0.0;
    double   peak_query_latency_ms      = 0.0;
    double   last_query_latency_ms      = 0.0;

    // HE evaluation load
    uint64_t total_he_multiplications   = 0;
    uint64_t total_he_additions         = 0;
    uint64_t total_he_relinearizations  = 0;
    double   avg_he_ops_per_query       = 0.0;
    double   avg_multiplicative_depth   = 0.0;
    double   last_multiplicative_depth  = 0.0;

    // Filter evaluation
    double   avg_filter_eval_ms         = 0.0;
    double   last_filter_eval_ms        = 0.0;
    uint64_t total_predicates_evaluated = 0;

    // Storage I/O
    double   avg_batch_load_ms          = 0.0;
    double   last_batch_load_ms         = 0.0;
    uint64_t total_bytes_read           = 0;
    uint64_t total_batches_loaded       = 0;

    // System resources (updated by background poller)
    uint64_t used_memory_bytes          = 0;
    uint64_t available_memory_bytes     = 0;
    double   cpu_utilization_pct        = 0.0;

    // Timestamp of last update (nanoseconds since steady_clock epoch)
    int64_t  last_update_ns             = 0;
};

} // namespace hegadb::server::metrics
