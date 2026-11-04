#include <hegadb/server/metrics/ComponentLogger.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/sinks/rotating_file_sink.h>
#include <mutex>
#include <unordered_map>

namespace hegadb::server::metrics {

std::shared_ptr<spdlog::logger> ComponentLogger::get(std::string const& component) {
    static std::mutex mutex;
    static std::unordered_map<std::string, std::shared_ptr<spdlog::logger>> loggers;
    
    std::lock_guard<std::mutex> lock(mutex);
    
    auto it = loggers.find(component);
    if (it != loggers.end()) {
        return it->second;
    }
    
    // Create new logger with same sinks as default logger
    auto default_logger = spdlog::default_logger();
    auto sinks = default_logger->sinks();
    
    auto logger = std::make_shared<spdlog::logger>(component, sinks.begin(), sinks.end());
    
    // Set pattern with component name
    std::string pattern = "[%Y-%m-%d %H:%M:%S.%e] [" + component + "] [%^%l%$] %v";
    logger->set_pattern(pattern);
    
    // Inherit global level
    logger->set_level(spdlog::get_level());
    
    // Register logger
    spdlog::register_logger(logger);
    
    // Store and return
    loggers[component] = logger;
    return logger;
}

void ComponentLogger::applyConfig(logging::LoggingConfig const& config) {
    static std::mutex mutex;
    static std::unordered_map<std::string, std::shared_ptr<spdlog::logger>> loggers;
    
    std::lock_guard<std::mutex> lock(mutex);
    
    for (auto const& [name, logger] : loggers) {
        logger->set_level(config.level);
        logger->flush_on(spdlog::level::info);
    }
}

} // namespace hegadb::server::metrics
