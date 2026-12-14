#ifndef PLAINTEXT_QUERY_ENGINE_OPERATOR_H
#define PLAINTEXT_QUERY_ENGINE_OPERATOR_H

#include "hegadb/plaintext_query_engine/Batch.h"
#include "hegadb/plaintext_query_engine/Result.h"
#include "hegadb/plaintext_query_engine/Schema.h"
#include "hegadb/plaintext_query_engine/Status.h"

#include <optional>

namespace hegadb::plaintext {

class Operator {

public:
    virtual ~Operator() = default;
    virtual Status open() = 0;
    virtual Result<std::optional<Batch>> next() = 0;
    virtual void close() = 0;
    virtual Schema const& outputSchema() const = 0;
};

}

#endif // !PLAINTEXT_QUERY_ENGINE_OPERATOR_H
