#pragma once

#include "hegadb/transport/CatalogClientTransport.h"

#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace hegadb::test {

struct Disconnect { };
struct Fail { };
using Step = std::variant<transport::CatalogEvent, Disconnect, Fail>;

// A subscription stream that the test scripts one step at a time.
class ScriptedCatalogClient final : public transport::CatalogClientTransport {
public:
    using Clock = std::chrono::steady_clock;

    transport::CatalogVersion getCatalogVersion() override { return 1; }

    std::optional<transport::CatalogTable> getTable(std::string const&) override
    {
        return std::nullopt;
    }

    transport::CatalogDescription getCatalog() override { return { 1, { { "users", { } } } }; }

    void subscribe(std::function<bool(transport::CatalogEvent const&)> on_event,
        std::stop_token stop) override
    {
        recordCall();
        while (auto step = nextStep(stop)) {
            if (std::holds_alternative<Disconnect>(*step))
                return;
            if (std::holds_alternative<Fail>(*step))
                throw std::runtime_error("scripted failure");
            if (!on_event(std::get<transport::CatalogEvent>(*step))) {
                recordRejection();
                return;
            }
        }
    }

    void push(Step step)
    {
        {
            std::lock_guard lock(mutex_);
            steps_.push_back(std::move(step));
        }
        step_added_.notify_all();
    }

    std::size_t calls() const
    {
        std::lock_guard lock(mutex_);
        return calls_.size();
    }

    int rejected() const
    {
        std::lock_guard lock(mutex_);
        return rejected_;
    }

    // Time between subscribe call number index and the one after it.
    std::chrono::milliseconds delayAfterCall(std::size_t index) const
    {
        std::lock_guard lock(mutex_);
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            calls_.at(index + 1) - calls_.at(index));
    }

private:
    std::optional<Step> nextStep(std::stop_token stop)
    {
        std::unique_lock lock(mutex_);
        if (!step_added_.wait(lock, stop, [this] { return !steps_.empty(); }))
            return std::nullopt;

        Step step = std::move(steps_.front());
        steps_.pop_front();
        return step;
    }

    void recordCall()
    {
        std::lock_guard lock(mutex_);
        calls_.push_back(Clock::now());
    }

    void recordRejection()
    {
        std::lock_guard lock(mutex_);
        ++rejected_;
    }

    mutable std::mutex mutex_;
    std::condition_variable_any step_added_;
    std::deque<Step> steps_;
    std::vector<Clock::time_point> calls_;
    int rejected_ = 0;
};

}
