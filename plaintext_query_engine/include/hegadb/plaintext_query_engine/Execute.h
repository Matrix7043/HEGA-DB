#ifndef PLAINTEXT_QUERY_ENGINE_EXECUTE_H
#define PLAINTEXT_QUERY_ENGINE_EXECUTE_H

#include "hegadb/plaintext_query_engine/Operator.h"
#include "hegadb/plaintext_query_engine/Result.h"
#include "hegadb/plaintext_query_engine/Table.h"

namespace hegadb::plaintext {

Result<Table> execute(Operator& root);

}

#endif // !PLAINTEXT_QUERY_ENGINE_EXECUTE_H
