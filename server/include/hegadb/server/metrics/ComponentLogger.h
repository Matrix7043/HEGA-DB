#pragma once

#include <spdlog/spdlog.h>
#include <memory>
#include <string>
#include <hegadb/logging/LoggingConfig.h>

namespace hegadb::server::metrics {

class ComponentLogger {
public:
    // Returns a named spdlog logger. Creates and registers it on first call.
    // Subsequent calls return the cached instance. Thread-safe.
    static std::shared_ptr<spdlog::logger> get(std::string const& component);

    // Called once from main.cpp after logging::initialize().
    // Applies the same sinks and level to all component loggers.
    static void applyConfig(logging::LoggingConfig const& config);
};

} // namespace hegadb::server::metrics
