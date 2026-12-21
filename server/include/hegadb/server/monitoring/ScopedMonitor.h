#ifndef HEGADB_SERVER_MONITORING_SCOPED_MONITOR_H
#define HEGADB_SERVER_MONITORING_SCOPED_MONITOR_H

#include <hegadb/logging/Logger.h>
#include <hegadb/server/monitoring/ResourceMonitor.h>

#include <chrono>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace hegadb::server::monitoring {

/**
 * @brief RAII scope timer and resource utilization logger.
 *
 * Emits a structured key=value log entry on destruction via hegadb::logging.
 */
class ScopedMonitor {
public:
    ScopedMonitor(
        std::string_view operation,
        std::string_view request_id = {},
        spdlog::level::level_enum level = spdlog::level::info,
        bool track_resources = true)
        : operation_(operation)
        , request_id_(request_id)
        , level_(level)
        , track_resources_(track_resources)
        , start_time_(std::chrono::steady_clock::now())
    {
        if (track_resources_) {
            start_res_ = ResourceSnapshot::capture(false);
        }
    }

    ~ScopedMonitor()
    {
        try {
            emit();
        } catch (...) {
        }
    }

    ScopedMonitor(ScopedMonitor const&) = delete;
    ScopedMonitor& operator=(ScopedMonitor const&) = delete;

    ScopedMonitor& setStatus(std::string_view status)
    {
        status_ = std::string(status);
        return *this;
    }

    ScopedMonitor& setLevel(spdlog::level::level_enum level)
    {
        level_ = level;
        return *this;
    }

    ScopedMonitor& field(std::string_view key, std::string_view value)
    {
        fields_.emplace_back(std::string(key), sanitize(value));
        return *this;
    }

    ScopedMonitor& field(std::string_view key, std::string const& value)
    {
        return field(key, std::string_view(value));
    }

    ScopedMonitor& field(std::string_view key, char const* value)
    {
        return field(key, value ? std::string_view(value) : std::string_view("null"));
    }

    template<typename T>
        requires std::is_arithmetic_v<T>
    ScopedMonitor& field(std::string_view key, T value)
    {
        if constexpr (std::is_floating_point_v<T>) {
            std::ostringstream oss;
            oss << std::fixed << std::setprecision(2) << value;
            fields_.emplace_back(std::string(key), oss.str());
        } else {
            fields_.emplace_back(std::string(key), std::to_string(value));
        }
        return *this;
    }

    double elapsedMs() const
    {
        auto const now = std::chrono::steady_clock::now();
        return std::chrono::duration<double, std::milli>(now - start_time_).count();
    }

private:
    static std::string sanitize(std::string_view value)
    {
        bool needs_quotes = value.empty()
            || value.find(' ') != std::string_view::npos
            || value.find('=') != std::string_view::npos;
        if (!needs_quotes) {
            return std::string(value);
        }
        std::string out;
        out.reserve(value.size() + 2);
        out.push_back('"');
        for (char c : value) {
            if (c == '"' || c == '\n' || c == '\r') {
                out.push_back(' ');
            } else {
                out.push_back(c);
            }
        }
        out.push_back('"');
        return out;
    }

    void emit() const
    {
        auto const duration_ms = elapsedMs();

        std::ostringstream oss;
        oss << std::fixed << std::setprecision(2);
        oss << "event=op_complete op=" << operation_;
        if (!request_id_.empty()) {
            oss << " request_id=" << sanitize(request_id_);
        }
        oss << " status=" << status_
            << " duration_ms=" << duration_ms;

        for (auto const& [k, v] : fields_) {
            oss << ' ' << k << '=' << v;
        }

        if (track_resources_) {
            auto const end_res = ResourceSnapshot::capture(false);
            auto const delta = ResourceDelta::diff(start_res_, end_res);
            double const rss_mb = static_cast<double>(end_res.rss_bytes) / (1024.0 * 1024.0);
            oss << " cpu_user_ms=" << delta.user_cpu_ms
                << " cpu_sys_ms=" << delta.sys_cpu_ms
                << " rss_mb=" << rss_mb
                << " delta_rss_kb=" << delta.delta_rss_kb;
            if (delta.delta_io_read_bytes > 0 || delta.delta_io_write_bytes > 0) {
                oss << " io_read_kb=" << (delta.delta_io_read_bytes / 1024ULL)
                    << " io_write_kb=" << (delta.delta_io_write_bytes / 1024ULL);
            }
            if (delta.delta_major_faults > 0) {
                oss << " major_faults=" << delta.delta_major_faults;
            }
        }

        switch (level_) {
        case spdlog::level::trace:
            hegadb::logging::trace("{}", oss.str());
            break;
        case spdlog::level::debug:
            hegadb::logging::debug("{}", oss.str());
            break;
        case spdlog::level::warn:
            hegadb::logging::warn("{}", oss.str());
            break;
        case spdlog::level::err:
            hegadb::logging::error("{}", oss.str());
            break;
        case spdlog::level::critical:
            hegadb::logging::critical("{}", oss.str());
            break;
        case spdlog::level::info:
        default:
            hegadb::logging::info("{}", oss.str());
            break;
        }
    }

    std::string operation_;
    std::string request_id_;
    spdlog::level::level_enum level_;
    bool track_resources_;
    std::string status_ { "OK" };
    std::chrono::steady_clock::time_point start_time_;
    ResourceSnapshot start_res_ {};
    std::vector<std::pair<std::string, std::string>> fields_;
};

} // namespace hegadb::server::monitoring

#endif // HEGADB_SERVER_MONITORING_SCOPED_MONITOR_H
