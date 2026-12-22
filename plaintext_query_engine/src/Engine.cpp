#include "hegadb/plaintext_query_engine/Status.h"
#include <hegadb/plaintext_query_engine/Engine.h>

namespace hegadb::plaintext {

Result<Table> execute([[maybe_unused]] Plan const& plan)
{
    return Status();
}
Status executeStreaming([[maybe_unused]] Plan const& plan, [[maybe_unused]] BatchSink sink)
{
    return Status();
}

}
