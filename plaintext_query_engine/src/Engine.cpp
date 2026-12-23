#include "hegadb/plaintext_query_engine/Execute.h"
#include <hegadb/plaintext_query_engine/Engine.h>
#include <hegadb/plaintext_query_engine/PlanBuilder.h>
#include <hegadb/plaintext_query_engine/StatusMacros.h>

namespace hegadb::plaintext {

Result<Table> execute(Plan const& plan)
{
    PQE_ASSIGN_OR_RETURN(auto op, buildOperatorTree(plan));
    return execute(*op);
}
Status executeStreaming([[maybe_unused]] Plan const& plan, [[maybe_unused]] BatchSink sink)
{
    return Status();
}

}
