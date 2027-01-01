#include <hegadb/plaintext_query_engine/ConcurrencyGate.h>

#include <cstddef>
#include <mutex>
#include <string>
#include <utility>

namespace hegadb::plaintext {

ConcurrencyGate::Pass::Pass(ConcurrencyGate* gate) noexcept
    : gate_(gate)
{
}

ConcurrencyGate::Pass::~Pass()
{
    if (gate_ != nullptr) {
        gate_->leave();
    }
}

ConcurrencyGate::Pass::Pass(Pass&& other) noexcept
    : gate_(std::exchange(other.gate_, nullptr))
{
}

ConcurrencyGate::Pass& ConcurrencyGate::Pass::operator=(Pass&& other) noexcept
{
    if (this != &other) {
        if (gate_ != nullptr) {
            gate_->leave();
        }
        gate_ = std::exchange(other.gate_, nullptr);
    }
    return *this;
}

ConcurrencyGate::ConcurrencyGate(std::size_t maxQueries)
    : maxQueries_(maxQueries)
{
}

Result<ConcurrencyGate::Pass> ConcurrencyGate::enter()
{
    // Checking and counting under one lock: no other thread gets in between.
    std::lock_guard const lock(mutex_);
    if (active_ >= maxQueries_) {
        return Status::resourceExhausted("the engine already runs " + std::to_string(maxQueries_)
            + " queries, try again later");
    }
    ++active_;
    return Pass(this);
}

std::size_t ConcurrencyGate::active() const
{
    std::lock_guard const lock(mutex_);
    return active_;
}

void ConcurrencyGate::leave() noexcept
{
    std::lock_guard const lock(mutex_);
    --active_;
}

}
