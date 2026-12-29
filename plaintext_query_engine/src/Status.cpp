#include <hegadb/plaintext_query_engine/Status.h>

namespace hegadb::plaintext {

std::string_view toString(StatusCode code) noexcept
{
    // No default: the compiler then warns when a new code has no name here.
    switch (code) {
    case StatusCode::Ok:
        return "Ok";
    case StatusCode::InvalidArgument:
        return "InvalidArgument";
    case StatusCode::NotFound:
        return "NotFound";
    case StatusCode::AlreadyExists:
        return "AlreadyExists";
    case StatusCode::TypeMismatch:
        return "TypeMismatch";
    case StatusCode::ResourceExhausted:
        return "ResourceExhausted";
    case StatusCode::DeadlineExceeded:
        return "DeadlineExceeded";
    case StatusCode::Internal:
        return "Internal";
    }
    return "Unknown";
}

Status::Status(StatusCode code, std::string const& message)
    : code_(code)
    , message_(message)
{
}

Status Status::invalidArgument(std::string const& message)
{
    return Status(StatusCode::InvalidArgument, message);
}

Status Status::notFound(std::string const& message)
{
    return Status(StatusCode::NotFound, message);
}

Status Status::alreadyExists(std::string const& message)
{
    return Status(StatusCode::AlreadyExists, message);
}

Status Status::typeMismatch(std::string const& message)
{
    return Status(StatusCode::TypeMismatch, message);
}

Status Status::resourceExhausted(std::string const& message)
{
    return Status(StatusCode::ResourceExhausted, message);
}

Status Status::deadlineExceeded(std::string const& message)
{
    return Status(StatusCode::DeadlineExceeded, message);
}

Status Status::internal(std::string const& message)
{
    return Status(StatusCode::Internal, message);
}

bool Status::ok() const noexcept
{
    return StatusCode::Ok == code_;
}

StatusCode Status::code() const noexcept
{
    return code_;
}

std::string const& Status::message() const noexcept
{
    return message_;
}

}
