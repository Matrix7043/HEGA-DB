#include <hegadb/plaintext_query_engine/Engine.h>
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

#include <cstddef>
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

// Logs exactly one of finished, failed or cancelled, unless it throws. sent
// belongs to the caller, who still needs the counts after an exception.
void handle(EngineRequest const& request, EngineBatchWriter const& write, Limits const& limits,
    RequestContext const& context, ResultCounts& sent)
{
    auto const fail = [&](Status const& status) {
        // Write first: if it throws, the caller logs the failure instead.
        // The client gets the message, the log only the code.
        write(closingBatch(request.requestId, status));
        logFailed(context, status.code(), sent);
    };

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

    bool clientGone = false;
    Status const status = executeStreaming(plan.value(), [&](Table const& rows) {
        if (!write(toBatch(rows, request.requestId))) {
            clientGone = true;
            return Status::internal("the client has gone"); // stops the engine
        }
        sent.rows += rows.rowCount();
        ++sent.batches;
        return Status();
    });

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

transport::EngineServerTransport::RequestHandler makeRequestHandler(Limits const& limits)
{
    // Copies limits: the handler outlives this call. Nothing it holds ever
    // changes, which is what makes it thread-safe.
    return [limits](EngineRequest const& request, EngineBatchWriter const& write) {
        RequestContext const context = makeRequestContext(request.requestId, request.tables.size());
        ScopedTimer const timer(context); // first, so it logs last
        logReceived(context, countRows(request));

        ResultCounts sent;
        try {
            handle(request, write, limits, context, sent);
        } catch (...) {
            // No text: an exception's message may contain anything.
            logFailed(context, StatusCode::Internal, sent);
            throw; // the transport reports it to the client
        }
    };
}

}
