#include "hegadb/transport/grpc/GrpcEngineClient.h"
#include "hegadb/transport/grpc/EngineProtoConversion.h"
#include "hegadb/transport/grpc/EngineTransportLimits.h"

#include <grpcpp/grpcpp.h>

#include <chrono>
#include <optional>
#include <stdexcept>
#include <string>

namespace hegadb::transport::grpc {

namespace {

// Adding a huge timeout to the clock's time would overflow.
std::chrono::system_clock::time_point deadlineAfter(std::chrono::milliseconds timeout)
{
    using Clock = std::chrono::system_clock;
    Clock::time_point const now = Clock::now();
    if (timeout >= std::chrono::duration_cast<std::chrono::milliseconds>(Clock::time_point::max() - now)) {
        return Clock::time_point::max();
    }
    if (timeout.count() <= 0) {
        return now;
    }
    return now + timeout;
}

}

GrpcEngineClient::GrpcEngineClient(std::string const& address)
{
    ::grpc::ChannelArguments arguments;
    arguments.SetMaxReceiveMessageSize(kEngineMaxMessageBytes);
    arguments.SetMaxSendMessageSize(kEngineMaxMessageBytes);

    stub_ = PlaintextQueryEngine::NewStub(::grpc::CreateCustomChannel(
        address,
        ::grpc::InsecureChannelCredentials(),
        arguments));
}

EngineStatus GrpcEngineClient::executeStream(
    EngineRequest const& request,
    BatchCallback callback)
{
    protocol::engine::EngineRequest message;
    toProto(request, &message);

    ::grpc::ClientContext context;
    if (request.timeout.has_value()) {
        context.set_deadline(deadlineAfter(request.timeout.value()));
    }
    auto const reader = stub_->Execute(&context, message);

    std::optional<EngineStatus> closingStatus;
    protocol::engine::EngineResultBatch received;
    while (reader->Read(&received)) {
        EngineResultBatch const batch = fromProto(received);
        if (batch.lastBatch) {
            closingStatus = batch.status;
        }

        if (!callback(batch)) {
            context.TryCancel();
            // We ended this call ourselves, so its gRPC status is no news.
            static_cast<void>(reader->Finish());
            return { EngineStatusCode::Cancelled, "cancelled by the caller" };
        }
    }

    // Read returned false: no more messages. Only Finish says why.
    ::grpc::Status const status = reader->Finish();
    if (status.error_code() == ::grpc::StatusCode::DEADLINE_EXCEEDED) {
        return { EngineStatusCode::DeadlineExceeded, "the client's timeout passed" };
    }
    if (!status.ok()) {
        throw std::runtime_error(
            "engine call failed (gRPC code " + std::to_string(status.error_code()) + "): " + status.error_message());
    }
    if (!closingStatus.has_value()) {
        throw std::runtime_error("engine call failed: the stream ended without a closing batch");
    }
    return closingStatus.value();
}

std::string GrpcEngineClient::metrics()
{
    ::grpc::ClientContext context;
    GetMetricsResponse response;
    ::grpc::Status const status = stub_->GetMetrics(&context, GetMetricsRequest { }, &response);
    if (!status.ok()) {
        throw std::runtime_error("metrics call failed (gRPC code " + std::to_string(status.error_code())
            + "): " + status.error_message());
    }
    return response.text();
}

}
