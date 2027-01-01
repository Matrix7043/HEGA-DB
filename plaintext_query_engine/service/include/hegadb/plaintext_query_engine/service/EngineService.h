#ifndef PLAINTEXT_QUERY_ENGINE_SERVICE_ENGINE_SERVICE_H
#define PLAINTEXT_QUERY_ENGINE_SERVICE_ENGINE_SERVICE_H

#include <hegadb/plaintext_query_engine/ConcurrencyGate.h>
#include <hegadb/plaintext_query_engine/MemoryBudget.h>
#include <hegadb/plaintext_query_engine/Metrics.h>
#include <hegadb/plaintext_query_engine/service/Config.h>
#include <hegadb/transport/EngineServerTransport.h>

#include <memory>

namespace hegadb::plaintext::service {

// What all running requests share.
struct EngineResources {
    explicit EngineResources(Limits const& limits);

    MemoryBudget memory;
    ConcurrencyGate gate;
    Metrics metrics;
};

// The function a server transport calls for every request: maps it to a Plan,
// runs the engine and writes a complete stream, for rejected requests too.
// Safe to call from several threads at once.
transport::EngineServerTransport::RequestHandler makeRequestHandler(Limits const& limits);

// The same, with resources the caller can watch.
transport::EngineServerTransport::RequestHandler makeRequestHandler(
    Limits const& limits, std::shared_ptr<EngineResources> resources);

}

#endif // !PLAINTEXT_QUERY_ENGINE_SERVICE_ENGINE_SERVICE_H
