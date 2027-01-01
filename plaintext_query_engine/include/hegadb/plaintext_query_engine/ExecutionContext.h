#ifndef PLAINTEXT_QUERY_ENGINE_EXECUTION_CONTEXT_H
#define PLAINTEXT_QUERY_ENGINE_EXECUTION_CONTEXT_H

#include <hegadb/plaintext_query_engine/Deadline.h>
#include <hegadb/plaintext_query_engine/MemoryBudget.h>

namespace hegadb::plaintext {

// What one running query has to respect. By default nothing. Cheap to copy.
struct ExecutionContext {
    Deadline deadline { };
    MemoryBudget* budget { nullptr }; // not owned; nullptr: memory isn't counted
};

}

#endif // !PLAINTEXT_QUERY_ENGINE_EXECUTION_CONTEXT_H
