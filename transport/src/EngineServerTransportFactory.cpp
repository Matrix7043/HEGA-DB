#include "hegadb/transport/EngineServerTransportFactory.h"
#include "hegadb/transport/grpc/GrpcEngineServer.h"

#include <memory>
#include <string>

namespace hegadb::transport {

std::unique_ptr<EngineServerTransport> EngineServerTransportFactory::createGrpc(
    std::string const& addr)
{
    return std::make_unique<grpc::GrpcEngineServer>(addr);
}

}
