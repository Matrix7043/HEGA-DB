#include <hegadb/server/metrics/MetricsUpdater.h>
#include <hegadb/server/metrics/ServerMetricsRegistry.h>

namespace hegadb::server::metrics {

static void ema_update(double& avg, double new_val, double alpha = 0.2) {
    if (avg == 0.0) avg = new_val;
    else avg = alpha * new_val + (1.0 - alpha) * avg;
}

// QueryTimer implementation
QueryTimer::QueryTimer() {
    start_ = std::chrono::steady_clock::now();
    ServerMetricsRegistry::instance().update([](ServerMetrics& m) {
        m.active_query_count++;
    });
}

QueryTimer::~QueryTimer() noexcept {
    try {
        auto end = std::chrono::steady_clock::now();
        auto elapsed_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start_).count();
        double elapsed_ms = elapsed_ns / 1000000.0;
        
        ServerMetricsRegistry::instance().update([this, elapsed_ms](ServerMetrics& m) {
            m.active_query_count--;
            m.total_queries_executed++;
            if (failed_) {
                m.total_queries_failed++;
            }
            ema_update(m.avg_query_latency_ms, elapsed_ms);
            if (elapsed_ms > m.peak_query_latency_ms) {
                m.peak_query_latency_ms = elapsed_ms;
            }
            m.last_query_latency_ms = elapsed_ms;
        });
    } catch (...) {
        // Destructors must not throw
    }
}

void QueryTimer::markFailed() {
    failed_ = true;
}

// HEOpCounter implementation
HEOpCounter::HEOpCounter(uint64_t mult_count, uint64_t add_count, uint32_t depth)
    : mult_count_(mult_count)
    , add_count_(add_count)
    , depth_(depth) {
}

HEOpCounter::~HEOpCounter() noexcept {
    try {
        ServerMetricsRegistry::instance().update([this](ServerMetrics& m) {
            m.total_he_multiplications += mult_count_;
            m.total_he_additions += add_count_;
            m.total_he_relinearizations += mult_count_; // one relin per mult
            ema_update(m.avg_he_ops_per_query, static_cast<double>(mult_count_ + add_count_));
            ema_update(m.avg_multiplicative_depth, static_cast<double>(depth_));
            m.last_multiplicative_depth = static_cast<double>(depth_);
        });
    } catch (...) {
        // Destructors must not throw
    }
}

// FilterTimer implementation
FilterTimer::FilterTimer() {
    start_ = std::chrono::steady_clock::now();
}

FilterTimer::~FilterTimer() noexcept {
    try {
        auto end = std::chrono::steady_clock::now();
        auto elapsed_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start_).count();
        double elapsed_ms = elapsed_ns / 1000000.0;
        
        ServerMetricsRegistry::instance().update([elapsed_ms](ServerMetrics& m) {
            ema_update(m.avg_filter_eval_ms, elapsed_ms);
            m.last_filter_eval_ms = elapsed_ms;
            m.total_predicates_evaluated++;
        });
    } catch (...) {
        // Destructors must not throw
    }
}

// StorageTimer implementation
StorageTimer::StorageTimer(size_t row_count) {
    start_ = std::chrono::steady_clock::now();
    estimated_bytes_ = row_count * 256;
}

StorageTimer::~StorageTimer() noexcept {
    try {
        auto end = std::chrono::steady_clock::now();
        auto elapsed_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start_).count();
        double elapsed_ms = elapsed_ns / 1000000.0;
        
        ServerMetricsRegistry::instance().update([this, elapsed_ms](ServerMetrics& m) {
            ema_update(m.avg_batch_load_ms, elapsed_ms);
            m.last_batch_load_ms = elapsed_ms;
            m.total_bytes_read += estimated_bytes_;
            m.total_batches_loaded++;
        });
    } catch (...) {
        // Destructors must not throw
    }
}

// SystemMetricsPoller implementation
SystemMetricsPoller::SystemMetricsPoller(std::chrono::milliseconds interval)
    : interval_(interval) {
}

SystemMetricsPoller::~SystemMetricsPoller() {
    stop();
}

void SystemMetricsPoller::start() {
    running_ = true;
    thread_ = std::thread([this]() {
        while (running_) {
            ServerMetricsRegistry::instance().pollSystemMetrics();
            std::this_thread::sleep_for(interval_);
        }
    });
}

void SystemMetricsPoller::stop() {
    running_ = false;
    if (thread_.joinable()) {
        thread_.join();
    }
}

} // namespace hegadb::server::metrics
