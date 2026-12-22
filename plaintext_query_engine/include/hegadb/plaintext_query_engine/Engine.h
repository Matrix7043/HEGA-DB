#ifndef PLAINTEXT_QUERY_ENGINE_ENGINE_H
#define PLAINTEXT_QUERY_ENGINE_ENGINE_H

#include "hegadb/plaintext_query_engine/Plan.h"
#include "hegadb/plaintext_query_engine/Result.h"
#include "hegadb/plaintext_query_engine/Table.h"

#include <functional>

namespace hegadb::plaintext {

using BatchSink = std::function<Status(Table const& batch)>;

Result<Table> execute(Plan const& plan);
Status executeStreaming(Plan const& plan, BatchSink sink);

}

#endif // !PLAINTEXT_QUERY_ENGINE_ENGINE_H
