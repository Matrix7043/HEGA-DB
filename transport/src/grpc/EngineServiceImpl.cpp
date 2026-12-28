#include "hegadb/transport/grpc/EngineServiceImpl.h"
#include "hegadb/transport/grpc/EngineProtoConversion.h"

#include <utility>

namespace hegadb::transport::grpc {

void EngineServiceImpl::setRequestHandler(EngineServerTransport::RequestHandler handler)
{
    handler_ = std::move(handler);
}

::grpc::Status EngineServiceImpl::Execute(
    ::grpc::ServerContext* /*context*/,
    protocol::engine::EngineRequest const* request,
    ::grpc::ServerWriter<protocol::engine::EngineResultBatch>* writer)
{
    if (!handler_) {
        return { ::grpc::StatusCode::FAILED_PRECONDITION, "no request handler configured" };
    }

    EngineBatchWriter const write = [writer](EngineResultBatch const& batch) {
        protocol::engine::EngineResultBatch message;
        toProto(batch, &message);
        return writer->Write(message);
    };

    try {
        handler_(fromProto(*request), write);
        return ::grpc::Status::OK;
    } catch (...) {
        // Fixed text: the exception's own may quote a cell value.
        return { ::grpc::StatusCode::INTERNAL, "internal error" };
    }
}

}
