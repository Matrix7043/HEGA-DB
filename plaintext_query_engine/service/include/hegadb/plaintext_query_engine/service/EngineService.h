#ifndef PLAINTEXT_QUERY_ENGINE_SERVICE_ENGINE_SERVICE_H
#define PLAINTEXT_QUERY_ENGINE_SERVICE_ENGINE_SERVICE_H

#include <hegadb/plaintext_query_engine/service/Config.h>
#include <hegadb/transport/EngineServerTransport.h>

namespace hegadb::plaintext::service {

// The function a server transport calls for every request: maps it to a Plan,
// runs the engine and writes a complete stream, for rejected requests too.
// Safe to call from several threads at once.
transport::EngineServerTransport::RequestHandler makeRequestHandler(Limits const& limits);

}

#endif // !PLAINTEXT_QUERY_ENGINE_SERVICE_ENGINE_SERVICE_H
