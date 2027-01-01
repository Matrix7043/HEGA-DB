#include <hegadb/logging/Logger.h>
#include <hegadb/plaintext_query_engine/service/LogEvents.h>

#include <cstddef>

namespace hegadb::plaintext::service {

void logReceived(RequestContext const& context, std::size_t rowsIn)
{
    logging::info("request={} event=received tables={} rows_in={}", context.requestId, context.tableCount, rowsIn);
}

void logPlanned(RequestContext const& context)
{
    logging::debug("request={} event=planned", context.requestId);
}

void logFinished(RequestContext const& context, ResultCounts const& sent)
{
    logging::info("request={} event=finished status={} rows_out={} batches={}",
        context.requestId, toString(StatusCode::Ok), sent.rows, sent.batches);
}

void logFailed(RequestContext const& context, StatusCode code, ResultCounts const& sent)
{
    logging::warn("request={} event=failed status={} rows_out={} batches={}",
        context.requestId, toString(code), sent.rows, sent.batches);
}

void logCancelled(RequestContext const& context, ResultCounts const& sent)
{
    logging::info("request={} event=cancelled rows_out={} batches={}", context.requestId, sent.rows, sent.batches);
}

}
