#ifndef PLAINTEXT_QUERY_ENGINE_SERVICE_LOG_EVENTS_H
#define PLAINTEXT_QUERY_ENGINE_SERVICE_LOG_EVENTS_H

#include <hegadb/plaintext_query_engine/RequestContext.h>
#include <hegadb/plaintext_query_engine/Status.h>

#include <cstddef>

namespace hegadb::plaintext::service {

// What the client has received so far.
struct ResultCounts {
    std::size_t rows { 0 };
    std::size_t batches { 0 }; // data batches, not the closing one
};

// The only log lines a request writes, besides ScopedTimer's. No parameter can
// hold a cell value, a name or a status message. Keep it that way: requests
// contain patient data.
void logReceived(RequestContext const& context, std::size_t rowsIn);
void logPlanned(RequestContext const& context);
void logFinished(RequestContext const& context, ResultCounts const& sent);
void logFailed(RequestContext const& context, StatusCode code, ResultCounts const& sent);
void logCancelled(RequestContext const& context, ResultCounts const& sent);

}

#endif // !PLAINTEXT_QUERY_ENGINE_SERVICE_LOG_EVENTS_H
