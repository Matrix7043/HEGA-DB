#ifndef ENGINE_SERVICE_IMPL_H
#define ENGINE_SERVICE_IMPL_H

#include "engine.pb.h"
#include "engine_service.grpc.pb.h"
#include "hegadb/transport/EngineServerTransport.h"

#include <grpcpp/grpcpp.h>

namespace hegadb::transport::grpc {

// Our implementation of the rpcs declared in engine_service.proto. gRPC calls
// them on its own threads, once per incoming call.
class EngineServiceImpl final : public PlaintextQueryEngine::Service {
public:
    void setRequestHandler(EngineServerTransport::RequestHandler handler);
    void setMetricsProvider(EngineServerTransport::MetricsProvider provider);

    ::grpc::Status Execute(
        ::grpc::ServerContext* context,
        protocol::engine::EngineRequest const* request,
        ::grpc::ServerWriter<protocol::engine::EngineResultBatch>* writer) override;

    ::grpc::Status GetMetrics(
        ::grpc::ServerContext* context,
        GetMetricsRequest const* request,
        GetMetricsResponse* response) override;

private:
    EngineServerTransport::RequestHandler handler_;
    EngineServerTransport::MetricsProvider metricsProvider_;
};

}

#endif // !ENGINE_SERVICE_IMPL_H
