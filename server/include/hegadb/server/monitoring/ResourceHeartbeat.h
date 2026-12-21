#ifndef HEGADB_SERVER_MONITORING_RESOURCE_HEARTBEAT_H
#define HEGADB_SERVER_MONITORING_RESOURCE_HEARTBEAT_H

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace hegadb::server::monitoring {

/**
 * @brief Periodic background logger for process CPU, memory, I/O, and CUDA utilization.
 */
class ResourceHeartbeat {
public:
    explicit ResourceHeartbeat(std::chrono::seconds interval = std::chrono::seconds(30));
    ~ResourceHeartbeat();

    ResourceHeartbeat(ResourceHeartbeat const&) = delete;
    ResourceHeartbeat& operator=(ResourceHeartbeat const&) = delete;

    void start();
    void stop();

private:
    void run(std::stop_token stop_token);

    std::chrono::seconds interval_;
    std::mutex mutex_;
    std::condition_variable_any cv_;
    std::jthread worker_;
};

} // namespace hegadb::server::monitoring

#endif // HEGADB_SERVER_MONITORING_RESOURCE_HEARTBEAT_H
