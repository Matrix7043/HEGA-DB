#ifndef PLAINTEXT_QUERY_ENGINE_LIMITS_H
#define PLAINTEXT_QUERY_ENGINE_LIMITS_H

#include <hegadb/plaintext_query_engine/Plan.h>

#include <chrono>
#include <cstddef>

namespace hegadb::plaintext {

// The caps the service enforces. Exactly at a cap is allowed.
struct Limits {
    std::size_t batchSize { kDefaultBatchSize };

    // Per request, over all its tables.
    std::size_t maxInputRows { 1'000'000 };
    std::size_t maxInputBytes { 256 * 1024 * 1024 };
    std::size_t maxResultRows { 1'000'000 };
    std::size_t maxResultBytes { 256 * 1024 * 1024 };
    std::chrono::milliseconds queryTimeout { 30'000 };

    // Over all requests that run at the same time.
    std::size_t maxConcurrentQueries { 8 };
    std::size_t memoryBudgetBytes { 1024 * 1024 * 1024 };
};

}

#endif // !PLAINTEXT_QUERY_ENGINE_LIMITS_H
