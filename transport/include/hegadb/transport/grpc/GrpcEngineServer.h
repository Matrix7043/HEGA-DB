#ifndef GRPC_ENGINE_SERVER_H
#define GRPC_ENGINE_SERVER_H

#include "hegadb/transport/EngineServerTransport.h"
#include "hegadb/transport/grpc/EngineServiceImpl.h"

#include <grpcpp/grpcpp.h>

#include <memory>
#include <string>

namespace hegadb::transport::grpc {

class GrpcEngineServer final : public EngineServerTransport {
public:
    explicit GrpcEngineServer(std::string address);
    ~GrpcEngineServer() override;

    void setRequestHandler(RequestHandler handler) override;
    void setMetricsProvider(MetricsProvider provider) override;

    void start() override;
    void wait() override;
    void shutdown() override;

    std::string address() const override;

private:
    void stop();

    std::string address_;

    // Declared before server_, so it is destroyed after it: the server calls
    // into the service until the server is gone.
    EngineServiceImpl service_;
    std::unique_ptr<::grpc::Server> server_;
};

}

#endif // !GRPC_ENGINE_SERVER_H
