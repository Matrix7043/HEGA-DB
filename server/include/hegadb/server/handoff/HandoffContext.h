#pragma once

#include <hegadb/server/metrics/ServerMetrics.h>
#include <cstdint>

namespace hegadb::server::handoff {

struct HandoffContext {
    metrics::ServerMetrics server_metrics;

    // From ClientHints proto field (will be populated by client in future)
    uint32_t client_available_threads      = 0;
    uint64_t client_available_memory_bytes = 0;
    double   client_cpu_utilization_pct    = 0.0;

    // Derived from SelectStatement
    uint32_t predicate_depth               = 0;
    uint32_t num_predicates                = 0;
    uint64_t estimated_row_count           = 0;
    bool     has_join                      = false;
    uint32_t num_projected_columns         = 0;
};

} // namespace hegadb::server::handoff
