#include <hegadb/plaintext_query_engine/MemoryBudget.h>

#include <atomic>
#include <cstddef>
#include <string>
#include <utility>
#include <variant>

namespace hegadb::plaintext {

std::size_t estimatedBytes(Value const& value)
{
    std::size_t bytes = sizeof(Value);
    if (auto const* const text = std::get_if<std::string>(&value)) {
        bytes += text->size();
    }
    return bytes;
}

std::size_t estimatedBytes(Row const& row)
{
    std::size_t bytes = 0;
    for (Value const& value : row) {
        bytes += estimatedBytes(value);
    }
    return bytes;
}

std::size_t estimatedBytes(Table const& table)
{
    std::size_t bytes = 0;
    for (std::size_t i = 0; i < table.schema().size(); ++i) {
        auto const column = table.column(table.schema().column(i).name);
        bytes += estimatedBytes(column.value()->values()); // a column is a vector of values, as a row is
    }
    return bytes;
}

MemoryBudget::MemoryBudget(std::size_t capacity) noexcept
    : capacity_(capacity)
{
}

std::size_t MemoryBudget::capacity() const noexcept
{
    return capacity_;
}

std::size_t MemoryBudget::bytesInUse() const noexcept
{
    return inUse_.load();
}

bool MemoryBudget::tryAdd(std::size_t bytes) noexcept
{
    std::size_t current = inUse_.load();
    do {
        // Not current + bytes > capacity_: the sum could wrap around.
        if (bytes > capacity_ - current) {
            return false;
        }
        // Stores the sum only if inUse_ is still current. If another thread was
        // faster, loads the new value into current, and we check again.
    } while (!inUse_.compare_exchange_weak(current, current + bytes));
    return true;
}

void MemoryBudget::subtract(std::size_t bytes) noexcept
{
    inUse_.fetch_sub(bytes);
}

MemoryReservation::MemoryReservation(MemoryBudget* budget) noexcept
    : budget_(budget)
{
}

MemoryReservation::~MemoryReservation()
{
    release();
}

MemoryReservation::MemoryReservation(MemoryReservation&& other) noexcept
    : budget_(other.budget_)
    , bytes_(std::exchange(other.bytes_, 0))
{
}

MemoryReservation& MemoryReservation::operator=(MemoryReservation&& other) noexcept
{
    if (this != &other) {
        release();
        budget_ = other.budget_;
        bytes_ = std::exchange(other.bytes_, 0);
    }
    return *this;
}

Status MemoryReservation::grow(std::size_t bytes)
{
    if (budget_ == nullptr) {
        return Status();
    }
    if (!budget_->tryAdd(bytes)) {
        return Status::resourceExhausted("the engine's memory budget of " + std::to_string(budget_->capacity())
            + " bytes is used up");
    }
    bytes_ += bytes;
    return Status();
}

void MemoryReservation::release() noexcept
{
    if (budget_ != nullptr) {
        budget_->subtract(std::exchange(bytes_, 0));
    }
}

std::size_t MemoryReservation::bytes() const noexcept
{
    return bytes_;
}

}
