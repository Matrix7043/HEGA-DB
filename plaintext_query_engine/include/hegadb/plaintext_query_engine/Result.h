#ifndef PLAINTEXT_QUERY_ENGINE_RESULT_H
#define PLAINTEXT_QUERY_ENGINE_RESULT_H

// Result<T>: the return type of every engine function that can fail.
//
// It holds EITHER a T (success) OR a non-ok Status (failure). Never both,
// never neither. Callers check ok() first, then read value() or status().
//
//     Result<std::size_t> r = findSomething();
//     if (!r.ok()) {
//         return r.status();          // pass the error up
//     }
//     std::size_t found = r.value();  // safe: we checked ok()
//

#include <hegadb/plaintext_query_engine/Status.h>

#include <cassert>
#include <type_traits>
#include <utility>
#include <variant>

namespace hegadb::plaintext {

template<typename T>
class Result {
    // A Result<Status> would be ambiguous: is a Status the value or the error?
    static_assert(!std::is_same_v<T, Status>, "Result<Status> is not allowed; return Status instead");

public:
    // Success. Deliberately NOT explicit, so a function returning Result<T>
    // can simply write `return value;`.
    Result(T value)
        : state_(std::move(value))
    {
    }

    // Failure. Also not explicit, so `return Status::notFound("...");` works.
    // An OK status carries no error, so it must not be used here.
    Result(Status status)
        : state_(std::move(status))
    {
        assert(!std::get<Status>(state_).ok() && "Result built from an OK Status: return a value instead");

        // Release builds have no assert. Keep the invariant anyway: a Result
        // that holds a Status must hold an ERROR.
        if (std::get<Status>(state_).ok()) {
            state_ = Status::internal("Result built from an OK Status");
        }
    }

    // True when this Result holds a value.
    bool ok() const noexcept
    {
        return std::holds_alternative<T>(state_);
    }

    // The value. Precondition: ok().
    T const& value() const
    {
        assert(ok() && "value() called on a failed Result: check ok() first");
        return std::get<T>(state_);
    }

    // Same, but lets the caller modify (or move out) the value.
    T& value()
    {
        assert(ok() && "value() called on a failed Result: check ok() first");
        return std::get<T>(state_);
    }

    // The error, or an OK Status when this Result holds a value.
    // Returned by value because an OK Status isn't stored anywhere.
    Status status() const
    {
        if (ok()) {
            return Status { };
        }
        return std::get<Status>(state_);
    }

private:
    // Exactly one of the two at any time: that's what std::variant is for.
    std::variant<T, Status> state_;
};

} // namespace hegadb::plaintext

#endif // PLAINTEXT_QUERY_ENGINE_RESULT_H
