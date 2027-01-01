#include <hegadb/plaintext_query_engine/Deadline.h>

#include <algorithm>
#include <chrono>

namespace hegadb::plaintext {

Deadline::Deadline(Clock::time_point at) noexcept
    : at_(at)
{
}

Deadline Deadline::after(Clock::time_point start, std::chrono::milliseconds timeout) noexcept
{
    // Compared in milliseconds: converting a huge timeout to the clock's
    // nanoseconds would overflow.
    auto const longest = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::time_point::max() - start);
    if (timeout >= longest) {
        return Deadline();
    }
    if (timeout.count() <= 0) {
        return Deadline(start);
    }
    return Deadline(start + timeout);
}

Deadline Deadline::sooner(Deadline const& a, Deadline const& b) noexcept
{
    return Deadline(std::min(a.at_, b.at_));
}

bool Deadline::expired() const noexcept
{
    return Clock::now() >= at_;
}

Status Deadline::check() const
{
    if (expired()) {
        return Status::deadlineExceeded("the query ran out of time");
    }
    return Status();
}

}
