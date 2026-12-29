#ifndef PLAINTEXT_QUERY_ENGINE_REQUEST_CONTEXT_H
#define PLAINTEXT_QUERY_ENGINE_REQUEST_CONTEXT_H

#include <chrono>
#include <cstddef>
#include <string>

namespace hegadb::plaintext {

// What the logs may know about a request. Nothing in here comes from a table.
struct RequestContext {
    std::string requestId; // loggable form, see below
    std::chrono::steady_clock::time_point start;
    std::size_t tableCount { 0 };
};

// The ID itself if it is 1 to 64 letters, digits, '-', '_' or '.', otherwise
// "<invalid>". A line break in an ID could forge a log line.
std::string loggableRequestId(std::string const& requestId);

// Stores the loggable ID and starts the clock.
RequestContext makeRequestContext(std::string const& requestId, std::size_t tableCount);

}

#endif // !PLAINTEXT_QUERY_ENGINE_REQUEST_CONTEXT_H
