#include <hegadb/plaintext_query_engine/ConcurrencyGate.h>
#include <hegadb/plaintext_query_engine/Deadline.h>
#include <hegadb/plaintext_query_engine/Engine.h>
#include <hegadb/plaintext_query_engine/ExecutionContext.h>
#include <hegadb/plaintext_query_engine/MemoryBudget.h>
#include <hegadb/plaintext_query_engine/Plan.h>
#include <hegadb/plaintext_query_engine/RequestContext.h>
#include <hegadb/plaintext_query_engine/Result.h>
#include <hegadb/plaintext_query_engine/Status.h>
#include <hegadb/plaintext_query_engine/StatusMacros.h>
#include <hegadb/plaintext_query_engine/Table.h>
#include <hegadb/plaintext_query_engine/service/EngineService.h>
#include <hegadb/plaintext_query_engine/service/LogEvents.h>
#include <hegadb/plaintext_query_engine/service/RequestMapper.h>
#include <hegadb/plaintext_query_engine/service/ScopedTimer.h>

#include <chrono>
#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace hegadb::plaintext::service {

namespace {

using transport::EngineBatchWriter;
using transport::EngineColumn;
using transport::EngineRequest;
using transport::EngineResultBatch;

// The columns the plan's result has, even when no row passes. Runs the same
// query over empty copies of the tables, so the engine works out the names.
Result<std::vector<EngineColumn>> resultColumns(Plan const& plan)
{
    Plan empty;
    for (auto const& [name, table] : plan.tables) {
        empty.tables.emplace(name, Table(name, table.schema()));
    }
    empty.join = plan.join;
    empty.projection = plan.projection;

    PQE_ASSIGN_OR_RETURN(Table const result, execute(empty));
    return toBatch(result, "").columns;
}

EngineResultBatch closingBatch(std::string const& requestId, Status const& status, std::vector<EngineColumn> columns = { })
{
    EngineResultBatch batch;
    batch.requestId = requestId;
    batch.columns = std::move(columns);
    batch.lastBatch = true;
    batch.status = toEngineStatus(status);
    return batch;
}

std::size_t countRows(EngineRequest const& request)
{
    std::size_t rows = 0;
    for (auto const& table : request.tables) {
        rows += table.rows.size();
    }
    return rows;
}

// The service's own timeout or the client's, whichever ends first.
Deadline deadlineOf(EngineRequest const& request, Limits const& limits, RequestContext const& context)
{
    Deadline const deadline = Deadline::after(context.start, limits.queryTimeout);
    if (!request.timeout.has_value()) {
        return deadline;
    }
    return Deadline::sooner(deadline, Deadline::after(context.start, request.timeout.value()));
}

Status checkResultLimits(ResultCounts const& sent, std::size_t bytesSent, Table const& next, Limits const& limits)
{
    if (sent.rows + next.rowCount() > limits.maxResultRows) {
        return Status::resourceExhausted("the result has more than " + std::to_string(limits.maxResultRows) + " rows");
    }
    if (bytesSent + estimatedBytes(next) > limits.maxResultBytes) {
        return Status::resourceExhausted("the result has more than " + std::to_string(limits.maxResultBytes) + " bytes");
    }
    return Status();
}

// Records the time since start when it goes out of scope, as ScopedTimer logs it.
class LatencyRecorder {

public:
    LatencyRecorder(Metrics& metrics, std::chrono::steady_clock::time_point start) noexcept
        : metrics_(metrics)
        , start_(start)
    {
    }
    ~LatencyRecorder()
    {
        metrics_.recordLatency(std::chrono::steady_clock::now() - start_);
    }
    LatencyRecorder(LatencyRecorder const&) = delete;
    LatencyRecorder& operator=(LatencyRecorder const&) = delete;

private:
    Metrics& metrics_;
    std::chrono::steady_clock::time_point const start_;
};

// Logs exactly one of finished, failed or cancelled, unless it throws. sent
// belongs to the caller, who still needs the counts after an exception.
void handle(EngineRequest const& request, EngineBatchWriter const& write, Limits const& limits,
    EngineResources& resources, RequestContext const& context, ResultCounts& sent)
{
    auto const fail = [&](Status const& status) {
        // Write first: if it throws, the caller logs the failure instead.
        // The client gets the message, the log only the code.
        write(closingBatch(request.requestId, status));
        logFailed(context, status.code(), sent);
        resources.metrics.recordError(status.code());
    };

    // Held until this function returns, in whatever way.
    Result<ConcurrencyGate::Pass> const pass = resources.gate.enter();
    if (!pass.ok()) {
        fail(pass.status());
        return;
    }
    MemoryReservation inputMemory(&resources.memory);
    if (Status const reserved = inputMemory.grow(inputBytes(request)); !reserved.ok()) {
        fail(reserved);
        return;
    }

    Result<Plan> const plan = toPlan(request, limits);
    if (!plan.ok()) {
        fail(plan.status());
        return;
    }
    // executeStreaming validates too, but only after we've logged "planned".
    if (Status const valid = validate(plan.value()); !valid.ok()) {
        fail(valid);
        return;
    }
    logPlanned(context);

    ExecutionContext const execution { deadlineOf(request, limits, context), &resources.memory };
    std::size_t bytesSent = 0;
    bool clientGone = false;
    auto const send = [&](Table const& rows) {
        PQE_RETURN_IF_ERROR(checkResultLimits(sent, bytesSent, rows, limits));
        std::size_t const bytes = estimatedBytes(rows);
        MemoryReservation batchMemory(&resources.memory);
        PQE_RETURN_IF_ERROR(batchMemory.grow(bytes));

        if (!write(toBatch(rows, request.requestId))) {
            clientGone = true;
            return Status::internal("the client has gone"); // stops the engine
        }
        sent.rows += rows.rowCount();
        ++sent.batches;
        resources.metrics.recordBatch(rows.rowCount());
        bytesSent += bytes;
        return Status();
    };
    Status const status = executeStreaming(plan.value(), send, execution);

    if (clientGone) {
        logCancelled(context, sent);
        return;
    }
    if (!status.ok()) {
        fail(status);
        return;
    }

    Result<std::vector<EngineColumn>> const columns = resultColumns(plan.value());
    if (!columns.ok()) {
        fail(columns.status());
        return;
    }
    if (!write(closingBatch(request.requestId, status, columns.value()))) {
        logCancelled(context, sent);
        return;
    }
    logFinished(context, sent);
}

}

EngineResources::EngineResources(Limits const& limits)
    : memory(limits.memoryBudgetBytes)
    , gate(limits.maxConcurrentQueries)
{
}

transport::EngineServerTransport::RequestHandler makeRequestHandler(Limits const& limits)
{
    return makeRequestHandler(limits, std::make_shared<EngineResources>(limits));
}

transport::EngineServerTransport::RequestHandler makeRequestHandler(
    Limits const& limits, std::shared_ptr<EngineResources> resources)
{
    // The handler outlives this call, so it copies limits and shares ownership
    // of resources, the only thing its threads change. That is thread-safe.
    return [limits, resources = std::move(resources)](EngineRequest const& request, EngineBatchWriter const& write) {
        RequestContext const context = makeRequestContext(request.requestId, request.tables.size());
        ScopedTimer const timer(context); // first, so it logs last
        LatencyRecorder const latency(resources->metrics, context.start);
        std::size_t const rowsIn = countRows(request);
        logReceived(context, rowsIn);
        resources->metrics.recordQuery(rowsIn);

        ResultCounts sent;
        try {
            handle(request, write, limits, *resources, context, sent);
        } catch (...) {
            // No text: an exception's message may contain anything.
            logFailed(context, StatusCode::Internal, sent);
            resources->metrics.recordError(StatusCode::Internal);
            throw; // the transport reports it to the client
        }
    };
}

}
