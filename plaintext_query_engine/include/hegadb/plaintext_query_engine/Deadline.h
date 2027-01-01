#ifndef PLAINTEXT_QUERY_ENGINE_DEADLINE_H
#define PLAINTEXT_QUERY_ENGINE_DEADLINE_H

#include <hegadb/plaintext_query_engine/Status.h>

#include <chrono>

namespace hegadb::plaintext {

// The moment a query must stop. Nothing interrupts the query: it has to ask.
class Deadline {

public:
    using Clock = std::chrono::steady_clock;

    Deadline() = default; // never expires
    explicit Deadline(Clock::time_point at) noexcept;

    // A timeout too large for the clock never expires.
    static Deadline after(Clock::time_point start, std::chrono::milliseconds timeout) noexcept;
    static Deadline sooner(Deadline const& a, Deadline const& b) noexcept;

    bool expired() const noexcept;
    Status check() const; // Ok, or DeadlineExceeded

private:
    Clock::time_point at_ { Clock::time_point::max() };
};

}

#endif // !PLAINTEXT_QUERY_ENGINE_DEADLINE_H
