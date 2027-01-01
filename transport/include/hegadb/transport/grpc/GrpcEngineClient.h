#ifndef GRPC_ENGINE_CLIENT_H
#define GRPC_ENGINE_CLIENT_H

#include "engine_service.grpc.pb.h"
#include "hegadb/transport/EngineClientTransport.h"

#include <memory>
#include <string>

namespace hegadb::transport::grpc {

class GrpcEngineClient final : public EngineClientTransport {
public:
    // Doesn't connect yet: the first call does.
    explicit GrpcEngineClient(std::string const& address);

    EngineStatus executeStream(
        EngineRequest const& request,
        BatchCallback callback) override;

    std::string metrics() override;

private:
    std::unique_ptr<PlaintextQueryEngine::Stub> stub_;
};

}

#endif // !GRPC_ENGINE_CLIENT_H
