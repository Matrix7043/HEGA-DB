#pragma once

#include <hegadb/server/metrics/ServerMetricsRegistry.h>
#include <chrono>
#include <atomic>
#include <thread>

namespace hegadb::server::metrics {

// Placed at entry of QueryExecutor::executeStreaming().
class QueryTimer {
public:
    QueryTimer();   // increments active_query_count
    ~QueryTimer();  // decrements active_query_count; updates latency fields; increments total_queries_executed
    void markFailed(); // call before destructor if query threw; increments total_queries_failed
    
    QueryTimer(QueryTimer const&) = delete;
    QueryTimer& operator=(QueryTimer const&) = delete;
    QueryTimer(QueryTimer&&) = delete;
    QueryTimer& operator=(QueryTimer&&) = delete;

private:
    std::chrono::steady_clock::time_point start_;
    bool failed_ = false;
};

// Placed at entry of ComparisonEvaluator::evaluateOpOnDiff().
class HEOpCounter {
public:
    // mult_count: expected number of EvalMult calls for this op
    // depth:      multiplicative depth contribution of this op
    explicit HEOpCounter(uint64_t mult_count, uint64_t add_count, uint32_t depth);
    ~HEOpCounter(); // writes all HE fields to registry
    
    HEOpCounter(HEOpCounter const&) = delete;
    HEOpCounter& operator=(HEOpCounter const&) = delete;
    HEOpCounter(HEOpCounter&&) = delete;
    HEOpCounter& operator=(HEOpCounter&&) = delete;

private:
    uint64_t mult_count_;
    uint64_t add_count_;
    uint32_t depth_;
};

// Placed at entry of FilterOperator::next().
class FilterTimer {
public:
    FilterTimer();
    ~FilterTimer(); // updates avg_filter_eval_ms, last_filter_eval_ms, total_predicates_evaluated
    
    FilterTimer(FilterTimer const&) = delete;
    FilterTimer& operator=(FilterTimer const&) = delete;
    FilterTimer(FilterTimer&&) = delete;
    FilterTimer& operator=(FilterTimer&&) = delete;

private:
    std::chrono::steady_clock::time_point start_;
};

// Placed in TableScanOperator::next() after nextBatch() succeeds.
class StorageTimer {
public:
    explicit StorageTimer(size_t row_count); // row_count used to estimate bytes (row_count * 256 as estimate)
    ~StorageTimer(); // updates avg_batch_load_ms, last_batch_load_ms, total_bytes_read, total_batches_loaded
    
    StorageTimer(StorageTimer const&) = delete;
    StorageTimer& operator=(StorageTimer const&) = delete;
    StorageTimer(StorageTimer&&) = delete;
    StorageTimer& operator=(StorageTimer&&) = delete;

private:
    std::chrono::steady_clock::time_point start_;
    size_t estimated_bytes_;
};

// Started once in main.cpp.
class SystemMetricsPoller {
public:
    explicit SystemMetricsPoller(std::chrono::milliseconds interval);
    ~SystemMetricsPoller(); // calls stop() if still running
    void start();
    void stop();

private:
    std::chrono::milliseconds interval_;
    std::atomic<bool> running_ { false };
    std::thread thread_;
};

} // namespace hegadb::server::metrics
