#ifndef PLAINTEXT_QUERY_ENGINE_MEMORY_BUDGET_H
#define PLAINTEXT_QUERY_ENGINE_MEMORY_BUDGET_H

#include <hegadb/plaintext_query_engine/Status.h>
#include <hegadb/plaintext_query_engine/Table.h>
#include <hegadb/plaintext_query_engine/Value.h>

#include <atomic>
#include <cstddef>

namespace hegadb::plaintext {

// Estimates: spare capacity, column names and indexes aren't counted.
std::size_t estimatedBytes(Value const& value);
std::size_t estimatedBytes(Row const& row);
std::size_t estimatedBytes(Table const& table);

// Counts the bytes all running queries use together. Safe to use from several
// threads. Doesn't allocate anything itself.
class MemoryBudget {

public:
    explicit MemoryBudget(std::size_t capacity) noexcept;

    MemoryBudget(MemoryBudget const&) = delete;
    MemoryBudget& operator=(MemoryBudget const&) = delete;

    std::size_t capacity() const noexcept;
    std::size_t bytesInUse() const noexcept; // never above capacity()

private:
    friend class MemoryReservation;

    bool tryAdd(std::size_t bytes) noexcept;
    void subtract(std::size_t bytes) noexcept;

    std::size_t const capacity_;
    std::atomic<std::size_t> inUse_ { 0 };
};

// One owner's share of a budget, given back by the destructor. The budget must
// outlive it. Without a budget, everything is allowed and nothing is counted.
class MemoryReservation {

public:
    MemoryReservation() = default;
    explicit MemoryReservation(MemoryBudget* budget) noexcept;
    ~MemoryReservation();

    MemoryReservation(MemoryReservation&& other) noexcept;
    MemoryReservation& operator=(MemoryReservation&& other) noexcept;
    MemoryReservation(MemoryReservation const&) = delete;
    MemoryReservation& operator=(MemoryReservation const&) = delete;

    // Takes all the bytes, or none and returns ResourceExhausted.
    Status grow(std::size_t bytes);
    void release() noexcept;
    std::size_t bytes() const noexcept;

private:
    MemoryBudget* budget_ { nullptr };
    std::size_t bytes_ { 0 };
};

}

#endif // !PLAINTEXT_QUERY_ENGINE_MEMORY_BUDGET_H
