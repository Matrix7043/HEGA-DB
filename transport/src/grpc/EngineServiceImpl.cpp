#include "hegadb/transport/grpc/EngineServiceImpl.h"
#include "hegadb/transport/grpc/EngineProtoConversion.h"

#include <algorithm>
#include <chrono>
#include <optional>
#include <utility>

namespace hegadb::transport::grpc {

namespace {

// gRPC says "no deadline" with the latest time there is.
std::optional<std::chrono::milliseconds> timeLeft(::grpc::ServerContext const& context)
{
    using Clock = std::chrono::system_clock;
    Clock::time_point const deadline = context.deadline();
    if (deadline == Clock::time_point::max()) {
        return std::nullopt;
    }
    auto const left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now());
    return std::max(left, std::chrono::milliseconds { 0 });
}

}

void EngineServiceImpl::setRequestHandler(EngineServerTransport::RequestHandler handler)
{
    handler_ = std::move(handler);
}

void EngineServiceImpl::setMetricsProvider(EngineServerTransport::MetricsProvider provider)
{
    metricsProvider_ = std::move(provider);
}

::grpc::Status EngineServiceImpl::Execute(
    ::grpc::ServerContext* context,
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
        EngineRequest engineRequest = fromProto(*request);
        engineRequest.timeout = timeLeft(*context);
        handler_(engineRequest, write);
        return ::grpc::Status::OK;
    } catch (...) {
        // Fixed text: the exception's own may quote a cell value.
        return { ::grpc::StatusCode::INTERNAL, "internal error" };
    }
}

::grpc::Status EngineServiceImpl::GetMetrics(
    ::grpc::ServerContext*,
    GetMetricsRequest const*,
    GetMetricsResponse* response)
{
    if (!metricsProvider_) {
        return { ::grpc::StatusCode::FAILED_PRECONDITION, "no metrics provider configured" };
    }
    try {
        response->set_text(metricsProvider_());
        return ::grpc::Status::OK;
    } catch (...) {
        return { ::grpc::StatusCode::INTERNAL, "internal error" };
    }
}

}
