#ifndef PLAINTEXT_QUERY_ENGINE_SERVICE_REQUEST_MAPPER_H
#define PLAINTEXT_QUERY_ENGINE_SERVICE_REQUEST_MAPPER_H

#include <hegadb/plaintext_query_engine/Plan.h>
#include <hegadb/plaintext_query_engine/Result.h>
#include <hegadb/plaintext_query_engine/Status.h>
#include <hegadb/plaintext_query_engine/Table.h>
#include <hegadb/plaintext_query_engine/service/Config.h>
#include <hegadb/transport/types/EngineTypes.h>

#include <string>

namespace hegadb::plaintext::service {

// What the request's rows and masks will take in the engine, by the rule of
// estimatedBytes. Known before anything is copied.
std::size_t inputBytes(transport::EngineRequest const& request);

// Checks only what a Plan can't express (duplicate names, missing types or
// data, the input limits). validate(Plan) does the rest.
Result<Plan> toPlan(transport::EngineRequest const& request, Limits const& limits);

// A data batch: every row of the table, lastBatch false, status Ok.
transport::EngineResultBatch toBatch(Table const& table, std::string const& requestId);

transport::EngineStatus toEngineStatus(Status const& status);

}

#endif // !PLAINTEXT_QUERY_ENGINE_SERVICE_REQUEST_MAPPER_H
