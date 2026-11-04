#include <hegadb/server/api/ExecuteQueryReceiver.h>
#include <hegadb/server/result/ResultEncoder.h>
#include <hegadb/server/handoff/HandoffContextBuilder.h>
#include <hegadb/server/handoff/HandoffDecision.h>
#include <hegadb/server/metrics/ComponentLogger.h>
#include <hegadb/server/planner/QueryPlanner.h>

namespace hegadb::server {

ExecuteQueryReceiver::ExecuteQueryReceiver(
    std::shared_ptr<catalog::Catalog const> catalog,
    std::shared_ptr<QueryExecutor> executor,
    std::unique_ptr<handoff::HandoffPolicy> policy)
    : catalog_(std::move(catalog))
    , executor_(std::move(executor))
    , policy_(std::move(policy))
{
}

protocol::QueryResponse ExecuteQueryReceiver::executeQuery(
    protocol::ExecuteQuery const& request)
{
    auto logger = metrics::ComponentLogger::get("receiver");
    logger->info("executeQuery: request_id={}", request.request_id().value());

    // Validate protocol version
    std::string error_message;
    if (!validateProtocolVersion(request.protocol_version(), error_message)) {
        return createResponse(
            request.protocol_version(),
            request.request_id(),
            protocol::STATUS_ERROR,
            error_message);
    }

    // Build handoff context and make a decision, same as the streaming path.
    // Only SELECT statements carry a WHERE clause worth analysing; DDL goes
    // straight through.
    if (request.statement().has_select_statement()) {
        auto const& select_stmt = request.statement().select_statement();
        handoff::HandoffContext handoff_ctx =
            handoff::HandoffContextBuilder{}
                .withServerMetrics()
                .withClientHints(request.client_hints())
                .withQueryProperties(select_stmt)
                .build();

        auto decision = policy_->decide(handoff_ctx);

        // For now both paths execute on the server; we just stamp the location
        // on the response so the caller (client CLI / tests) can observe it.
        // When true client-side execution is implemented, the CLIENT branch
        // should return raw encrypted data without running FHE operations.
        auto location = (decision == handoff::HandoffDecision::ExecuteOnClient)
            ? protocol::EXECUTION_LOCATION_CLIENT
            : protocol::EXECUTION_LOCATION_SERVER;

        if (decision == handoff::HandoffDecision::ExecuteOnClient) {
            logger->info("executeQuery: handoff → CLIENT (executing on server as stub)");
        }

        try {
            auto exec_result = executor_->execute(request);
            auto response = createResponse(
                request.protocol_version(),
                request.request_id(),
                protocol::STATUS_OK,
                "");
            response.set_execution_location(location);
            result::ResultEncoder::encode(exec_result, response);
            return response;
        } catch (std::exception const& e) {
            auto err = createResponse(
                request.protocol_version(),
                request.request_id(),
                protocol::STATUS_ERROR,
                std::string("Execution error: ") + e.what());
            err.set_execution_location(protocol::EXECUTION_LOCATION_UNSPECIFIED);
            return err;
        }
    }

    // DDL path — no handoff decision, no execution_location stamp needed.
    try {
        auto exec_result = executor_->execute(request);
        auto response = createResponse(
            request.protocol_version(),
            request.request_id(),
            protocol::STATUS_OK,
            "");
        result::ResultEncoder::encode(exec_result, response);
        return response;
    } catch (std::exception const& e) {
        return createResponse(
            request.protocol_version(),
            request.request_id(),
            protocol::STATUS_ERROR,
            std::string("Execution error: ") + e.what());
    }
}

void ExecuteQueryReceiver::executeQueryStream(
    protocol::ExecuteQuery const& request,
    BatchWriter writer)
{
    metrics::ComponentLogger::get("receiver")->info("executeQueryStream: request_id={}", request.request_id().value());
    
    std::string error_message;
    if (!validateProtocolVersion(request.protocol_version(), error_message)) {
        auto err_response = createResponse(
            request.protocol_version(),
            request.request_id(),
            protocol::STATUS_ERROR,
            error_message);
        err_response.set_execution_location(protocol::EXECUTION_LOCATION_UNSPECIFIED);
        writer(err_response);
        return;
    }

    try {
        // Build handoff context
        auto& select_stmt = request.statement().select_statement();
        handoff::HandoffContext handoff_ctx =
            handoff::HandoffContextBuilder{}
                .withServerMetrics()
                .withClientHints(request.client_hints())
                .withQueryProperties(select_stmt)
                .build();

        // Make handoff decision
        auto decision = policy_->decide(handoff_ctx);

        if (decision == handoff::HandoffDecision::ExecuteOnClient) {
            handleClientSideExecution(request, writer);
            return;
        }

        size_t batch_count = 0;
        executor_->executeStreaming(
            request,
            [&](execution::ExecutionBatch const& batch,
                execution::EncryptedMask const* mask,
                protocol::ResultMode mode) -> bool {
                ++batch_count;
                auto batch_response = createResponse(
                    request.protocol_version(),
                    request.request_id(),
                    protocol::STATUS_OK,
                    "");
                batch_response.set_execution_location(protocol::EXECUTION_LOCATION_SERVER);
                result::ResultEncoder::encodeBatch(batch, mask, mode, batch_response);
                return writer(batch_response);
            });

        if (batch_count == 0) {
            auto empty_response = createResponse(
                request.protocol_version(),
                request.request_id(),
                protocol::STATUS_OK,
                "");
            empty_response.set_execution_location(protocol::EXECUTION_LOCATION_SERVER);
            empty_response.mutable_result()->set_row_count(0);
            writer(empty_response);
        }
    } catch (std::exception const& e) {
        auto err_response = createResponse(
            request.protocol_version(),
            request.request_id(),
            protocol::STATUS_ERROR,
            std::string("Execution error: ") + e.what());
        err_response.set_execution_location(protocol::EXECUTION_LOCATION_UNSPECIFIED);
        writer(err_response);
    }
}

bool ExecuteQueryReceiver::validateProtocolVersion(
    protocol::ProtocolVersion const& version,
    std::string& error_message) const
{

    // Accept version 1.x
    if (version.major() != 1) {
        error_message = "unsupported protocol version: " + std::to_string(version.major()) + "." + std::to_string(version.minor());
        return false;
    }

    return true;
}

protocol::QueryResponse ExecuteQueryReceiver::createResponse(
    protocol::ProtocolVersion const& version,
    protocol::RequestId const& request_id,
    protocol::StatusCode status,
    std::string message) const
{

    protocol::QueryResponse response;
    *response.mutable_protocol_version() = version;
    *response.mutable_request_id() = request_id;
    response.mutable_status()->set_code(status);
    if (!message.empty()) {
        response.mutable_status()->set_message(message);
    }

    return response;
}

void ExecuteQueryReceiver::handleClientSideExecution(
    protocol::ExecuteQuery const& request,
    BatchWriter writer)
{
    metrics::ComponentLogger::get("receiver")->info(
        "handleClientSideExecution: request_id={}, delegating to client",
        request.request_id().value());

    // TODO: Implement client-side execution path
    // For now, we still execute on server but mark the response as CLIENT execution
    // This preserves functionality while signaling to the client that it SHOULD
    // have executed locally. In future iterations, this will return encrypted data
    // without performing FHE operations.

    try {
        size_t batch_count = 0;
        executor_->executeStreaming(
            request,
            [&](execution::ExecutionBatch const& batch,
                execution::EncryptedMask const* mask,
                protocol::ResultMode mode) -> bool {
                ++batch_count;
                auto batch_response = createResponse(
                    request.protocol_version(),
                    request.request_id(),
                    protocol::STATUS_OK,
                    "");
                // Mark as CLIENT execution location
                batch_response.set_execution_location(protocol::EXECUTION_LOCATION_CLIENT);
                result::ResultEncoder::encodeBatch(batch, mask, mode, batch_response);
                return writer(batch_response);
            });

        if (batch_count == 0) {
            auto empty_response = createResponse(
                request.protocol_version(),
                request.request_id(),
                protocol::STATUS_OK,
                "");
            empty_response.set_execution_location(protocol::EXECUTION_LOCATION_CLIENT);
            empty_response.mutable_result()->set_row_count(0);
            writer(empty_response);
        }
    } catch (std::exception const& e) {
        auto err_response = createResponse(
            request.protocol_version(),
            request.request_id(),
            protocol::STATUS_ERROR,
            std::string("Client-side execution error: ") + e.what());
        err_response.set_execution_location(protocol::EXECUTION_LOCATION_CLIENT);
        writer(err_response);
    }
}

} // namespace hegadb::server
