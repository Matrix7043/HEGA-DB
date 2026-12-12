#ifndef PLAINTEXT_QUERY_ENGINE_EVALUATE_H
#define PLAINTEXT_QUERY_ENGINE_EVALUATE_H

#include "hegadb/plaintext_query_engine/Expr.h"
#include "hegadb/plaintext_query_engine/Mask.h"
#include "hegadb/plaintext_query_engine/Result.h"
#include "hegadb/plaintext_query_engine/Table.h"

namespace hegadb::plaintext {

Result<Mask> evaluate(Expr const& expr, Table const& table);

}

#endif // !PLAINTEXT_QUERY_ENGINE_EVALUATE_H
