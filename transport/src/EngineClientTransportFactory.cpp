#include "hegadb/transport/EngineClientTransportFactory.h"
#include "hegadb/transport/grpc/GrpcEngineClient.h"

#include <memory>
#include <string>

namespace hegadb::transport {

std::unique_ptr<EngineClientTransport> EngineClientTransportFactory::createGrpc(
    std::string const& addr)
{
    return std::make_unique<grpc::GrpcEngineClient>(addr);
}

}
