#ifndef PLAINTEXT_QUERY_ENGINE_CONCURRENCY_GATE_H
#define PLAINTEXT_QUERY_ENGINE_CONCURRENCY_GATE_H

#include <hegadb/plaintext_query_engine/Result.h>

#include <cstddef>
#include <mutex>

namespace hegadb::plaintext {

// Lets a fixed number of queries run at the same time. Never waits: a query
// that doesn't fit is refused. Must outlive its passes.
class ConcurrencyGate {

public:
    // Proof that a query may run. Its destructor leaves the gate.
    class Pass {
    public:
        ~Pass();
        Pass(Pass&& other) noexcept;
        Pass& operator=(Pass&& other) noexcept;
        Pass(Pass const&) = delete;
        Pass& operator=(Pass const&) = delete;

    private:
        friend class ConcurrencyGate;
        explicit Pass(ConcurrencyGate* gate) noexcept;

        ConcurrencyGate* gate_; // nullptr once moved from
    };

    explicit ConcurrencyGate(std::size_t maxQueries);

    ConcurrencyGate(ConcurrencyGate const&) = delete;
    ConcurrencyGate& operator=(ConcurrencyGate const&) = delete;

    Result<Pass> enter(); // ResourceExhausted when full
    std::size_t active() const;

private:
    void leave() noexcept;

    std::size_t const maxQueries_;
    mutable std::mutex mutex_; // guards active_
    std::size_t active_ { 0 };
};

}

#endif // !PLAINTEXT_QUERY_ENGINE_CONCURRENCY_GATE_H
