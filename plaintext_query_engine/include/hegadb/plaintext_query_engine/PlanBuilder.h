#ifndef PLAINTEXT_QUERY_ENGINE_PLAN_BUILDER_H
#define PLAINTEXT_QUERY_ENGINE_PLAN_BUILDER_H

#include "hegadb/plaintext_query_engine/Operator.h"
#include "hegadb/plaintext_query_engine/Plan.h"
#include "hegadb/plaintext_query_engine/Result.h"

#include <memory>

namespace hegadb::plaintext {

Result<std::unique_ptr<Operator>> buildOperatorTree(Plan const& plan);
Result<std::unique_ptr<Operator>> buildOperatorTree(Plan&&) = delete;

}

#endif // !PLAINTEXT_QUERY_ENGINE_PLAN_BUILDER_H
