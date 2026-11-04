#include <hegadb/server/metrics/ServerMetricsRegistry.h>
#include <chrono>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>

namespace hegadb::server::metrics {

ServerMetricsRegistry& ServerMetricsRegistry::instance() {
    static ServerMetricsRegistry inst;
    return inst;
}

void ServerMetricsRegistry::update(std::function<void(ServerMetrics&)> mutator) {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    mutator(metrics_);
    metrics_.last_update_ns = std::chrono::steady_clock::now().time_since_epoch().count();
}

ServerMetrics ServerMetricsRegistry::snapshot() const {
    std::shared_lock<std::shared_mutex> lock(mutex_);
    return metrics_;
}

void ServerMetricsRegistry::pollSystemMetrics() {
    try {
        uint64_t mem_total = 0;
        uint64_t mem_available = 0;
        
        // Read /proc/meminfo
        std::ifstream meminfo("/proc/meminfo");
        if (meminfo.is_open()) {
            std::string line;
            while (std::getline(meminfo, line)) {
                if (line.find("MemTotal:") == 0) {
                    std::istringstream iss(line);
                    std::string label;
                    uint64_t value;
                    iss >> label >> value;
                    mem_total = value * 1024; // Convert from kB to bytes
                } else if (line.find("MemAvailable:") == 0) {
                    std::istringstream iss(line);
                    std::string label;
                    uint64_t value;
                    iss >> label >> value;
                    mem_available = value * 1024; // Convert from kB to bytes
                }
            }
            meminfo.close();
        }

        // Read /proc/stat for CPU utilization
        static uint64_t prev_total = 0;
        static uint64_t prev_busy = 0;
        double cpu_pct = 0.0;
        
        std::ifstream stat("/proc/stat");
        if (stat.is_open()) {
            std::string line;
            if (std::getline(stat, line)) {
                if (line.find("cpu ") == 0) {
                    std::istringstream iss(line);
                    std::string cpu_label;
                    uint64_t user, nice, system, idle, iowait, irq, softirq, steal;
                    iss >> cpu_label >> user >> nice >> system >> idle >> iowait >> irq >> softirq >> steal;
                    
                    uint64_t total_jiffies = user + nice + system + idle + iowait + irq + softirq + steal;
                    uint64_t busy_jiffies = total_jiffies - idle - iowait;
                    
                    if (prev_total > 0) {
                        uint64_t delta_total = total_jiffies - prev_total;
                        uint64_t delta_busy = busy_jiffies - prev_busy;
                        if (delta_total > 0) {
                            cpu_pct = 100.0 * static_cast<double>(delta_busy) / static_cast<double>(delta_total);
                        }
                    }
                    
                    prev_total = total_jiffies;
                    prev_busy = busy_jiffies;
                }
            }
            stat.close();
        }

        // Update metrics
        update([mem_total, mem_available, cpu_pct](ServerMetrics& m) {
            m.used_memory_bytes = mem_total - mem_available;
            m.available_memory_bytes = mem_available;
            m.cpu_utilization_pct = cpu_pct;
        });
    } catch (...) {
        // Silently ignore errors - do not throw
    }
}

} // namespace hegadb::server::metrics
