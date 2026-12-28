#ifndef ENGINE_SERVICE_IMPL_H
#define ENGINE_SERVICE_IMPL_H

#include "engine.pb.h"
#include "engine_service.grpc.pb.h"
#include "hegadb/transport/EngineServerTransport.h"

#include <grpcpp/grpcpp.h>

namespace hegadb::transport::grpc {

// Our implementation of the rpc declared in engine_service.proto. gRPC calls
// Execute on one of its own threads, once per incoming call.
class EngineServiceImpl final : public PlaintextQueryEngine::Service {
public:
    void setRequestHandler(EngineServerTransport::RequestHandler handler);

    ::grpc::Status Execute(
        ::grpc::ServerContext* context,
        protocol::engine::EngineRequest const* request,
        ::grpc::ServerWriter<protocol::engine::EngineResultBatch>* writer) override;

private:
    EngineServerTransport::RequestHandler handler_;
};

}

#endif // !ENGINE_SERVICE_IMPL_H
