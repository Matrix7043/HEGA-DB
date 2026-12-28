#include <hegadb/logging/Logger.h>
#include <hegadb/plaintext_query_engine/Engine.h>
#include <hegadb/plaintext_query_engine/Plan.h>
#include <hegadb/plaintext_query_engine/Result.h>
#include <hegadb/plaintext_query_engine/Status.h>
#include <hegadb/plaintext_query_engine/StatusMacros.h>
#include <hegadb/plaintext_query_engine/Table.h>
#include <hegadb/plaintext_query_engine/service/EngineService.h>
#include <hegadb/plaintext_query_engine/service/RequestMapper.h>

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

void handle(EngineRequest const& request, EngineBatchWriter const& write, Limits const& limits)
{
    auto const fail = [&](Status const& status) {
        // Messages name tables and columns, never cell values.
        logging::warn("request '{}' failed: {}", request.requestId, status.message());
        write(closingBatch(request.requestId, status));
    };

    Result<Plan> const plan = toPlan(request, limits);
    if (!plan.ok()) {
        fail(plan.status());
        return;
    }

    std::size_t rowsSent = 0;
    bool clientGone = false;
    Status const status = executeStreaming(plan.value(), [&](Table const& rows) {
        if (!write(toBatch(rows, request.requestId))) {
            clientGone = true;
            return Status::internal("the client has gone"); // stops the engine
        }
        rowsSent += rows.rowCount();
        return Status();
    });

    if (clientGone) {
        logging::info("request '{}' cancelled after {} rows", request.requestId, rowsSent);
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
    write(closingBatch(request.requestId, status, columns.value()));
    logging::info("request '{}' done, {} rows", request.requestId, rowsSent);
}

}

transport::EngineServerTransport::RequestHandler makeRequestHandler(Limits const& limits)
{
    // Copies limits: the handler outlives this call. Nothing it holds ever
    // changes, which is what makes it thread-safe.
    return [limits](EngineRequest const& request, EngineBatchWriter const& write) {
        handle(request, write, limits);
    };
}

}
