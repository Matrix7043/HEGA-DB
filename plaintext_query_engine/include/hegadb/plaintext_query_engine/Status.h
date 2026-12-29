#ifndef PLAINTEXT_QUERY_ENGINE_STATUS_H
#define PLAINTEXT_QUERY_ENGINE_STATUS_H

#include <string>
#include <string_view>

namespace hegadb::plaintext {

enum class StatusCode {
    Ok,
    InvalidArgument,
    NotFound,
    AlreadyExists,
    TypeMismatch,
    ResourceExhausted,
    DeadlineExceeded,
    Internal
};

// The enumerator's own name, for example "NotFound". "Unknown" for a value
// outside the enum.
std::string_view toString(StatusCode code) noexcept;

class [[nodiscard]] Status {

public:
    Status() = default; // Ok, empty message
    Status(StatusCode code, std::string const& message);

    static Status invalidArgument(std::string const& message);
    static Status notFound(std::string const& message);
    static Status alreadyExists(std::string const& message);
    static Status typeMismatch(std::string const& message);
    static Status resourceExhausted(std::string const& message);
    static Status deadlineExceeded(std::string const& message);
    static Status internal(std::string const& message);

    bool ok() const noexcept;
    StatusCode code() const noexcept;
    std::string const& message() const noexcept;

private:
    StatusCode code_ { StatusCode::Ok };
    std::string message_ { };
};

}

#endif // !PLAINTEXT_QUERY_ENGINE_STATUS_H
