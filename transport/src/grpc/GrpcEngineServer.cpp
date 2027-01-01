#include "hegadb/transport/grpc/GrpcEngineServer.h"
#include "hegadb/transport/grpc/EngineTransportLimits.h"

#include <grpcpp/health_check_service_interface.h>

#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

namespace hegadb::transport::grpc {

GrpcEngineServer::GrpcEngineServer(std::string address)
    : address_(std::move(address))
{
}

GrpcEngineServer::~GrpcEngineServer()
{
    stop();
}

void GrpcEngineServer::setRequestHandler(RequestHandler handler)
{
    service_.setRequestHandler(std::move(handler));
}

void GrpcEngineServer::setMetricsProvider(MetricsProvider provider)
{
    service_.setMetricsProvider(std::move(provider));
}

void GrpcEngineServer::start()
{
    if (server_) {
        throw std::runtime_error("the engine server was already started");
    }

    // gRPC's own grpc.health.v1.Health service. Applies to servers built
    // after this call.
    ::grpc::EnableDefaultHealthCheckService(true);

    int port = 0;
    ::grpc::ServerBuilder builder;
    builder.AddListeningPort(address_, ::grpc::InsecureServerCredentials(), &port);
    builder.SetMaxReceiveMessageSize(kEngineMaxMessageBytes);
    builder.SetMaxSendMessageSize(kEngineMaxMessageBytes);

    // On Linux two gRPC servers may share one port by default, and would then
    // share the clients. A port in use must be an error.
    builder.AddChannelArgument(GRPC_ARG_ALLOW_REUSEPORT, 0);

    builder.RegisterService(&service_);

    std::unique_ptr<::grpc::Server> server = builder.BuildAndStart();
    if (!server || port == 0) {
        throw std::runtime_error("the engine server can't listen on '" + address_ + "'");
    }

    // The server as a whole ("") already reports serving; this adds our service.
    server->GetHealthCheckService()->SetServingStatus(PlaintextQueryEngine::service_full_name(), true);

    server_ = std::move(server);
    address_ = address_.substr(0, address_.rfind(':') + 1) + std::to_string(port);
}

void GrpcEngineServer::wait()
{
    if (server_) {
        server_->Wait();
    }
}

void GrpcEngineServer::shutdown()
{
    stop();
}

std::string GrpcEngineServer::address() const
{
    return address_;
}

// Doesn't reset server_: another thread may still be inside wait().
void GrpcEngineServer::stop()
{
    if (server_) {
        server_->Shutdown();
    }
}

}
