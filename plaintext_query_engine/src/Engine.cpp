#include <hegadb/plaintext_query_engine/Engine.h>
#include <hegadb/plaintext_query_engine/Execute.h>
#include <hegadb/plaintext_query_engine/Operator.h>
#include <hegadb/plaintext_query_engine/PlanBuilder.h>
#include <hegadb/plaintext_query_engine/StatusMacros.h>

namespace hegadb::plaintext {

namespace {

// Everything except close(), so the PQE_ macros can return early.
Status stream(Operator& op, BatchSink const& sink)
{
    PQE_RETURN_IF_ERROR(op.open());
    while (true) {
        PQE_ASSIGN_OR_RETURN(auto batch, op.next());
        if (!batch.has_value())
            return Status();
        auto const& table = batch.value().rows;
        if (table.rowCount() > 0)
            PQE_RETURN_IF_ERROR(sink(table));
    }
}

}

Result<Table> execute(Plan const& plan, ExecutionContext const& context)
{
    PQE_ASSIGN_OR_RETURN(auto op, buildOperatorTree(plan, context));
    return execute(*op);
}

Status executeStreaming(Plan const& plan, BatchSink sink, ExecutionContext const& context)
{
    if (sink == nullptr)
        return Status::invalidArgument("sink cannot be empty/nullptr");

    PQE_ASSIGN_OR_RETURN(auto op, buildOperatorTree(plan, context));
    Status result = stream(*op, sink);
    op->close();
    return result;
}

}
