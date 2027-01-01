#ifndef PLAINTEXT_QUERY_ENGINE_METRICS_H
#define PLAINTEXT_QUERY_ENGINE_METRICS_H

#include <hegadb/plaintext_query_engine/Status.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>

namespace hegadb::plaintext {

// Counts what the service does, since it started. Safe to use from several
// threads. Holds numbers only: no name, ID or value can get in.
class Metrics {

public:
    Metrics() = default;
    Metrics(Metrics const&) = delete;
    Metrics& operator=(Metrics const&) = delete;

    void recordQuery(std::size_t rowsIn) noexcept;
    void recordBatch(std::size_t rowsOut) noexcept;
    void recordError(StatusCode code) noexcept; // Ok isn't an error: ignored
    void recordLatency(std::chrono::nanoseconds duration) noexcept;

    // Prometheus text format. The bytes come from the memory budget, which
    // already counts them.
    std::string render(std::size_t memoryBytesInUse) const;

private:
    using Counter = std::atomic<std::uint64_t>;

    static constexpr std::size_t kCodes = static_cast<std::size_t>(StatusCode::Internal) + 1;
    static constexpr std::size_t kBounds = 12;

    Counter queries_ { 0 };
    Counter rowsIn_ { 0 };
    Counter rowsOut_ { 0 };
    Counter batches_ { 0 };
    std::array<Counter, kCodes> errors_ { };
    std::array<Counter, kBounds + 1> buckets_ { }; // not cumulative; the last one is +Inf
    Counter latencyMicroseconds_ { 0 };
};

}

#endif // !PLAINTEXT_QUERY_ENGINE_METRICS_H
