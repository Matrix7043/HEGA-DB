#ifndef PLAINTEXT_QUERY_ENGINE_FILTER_OPERATOR_H
#define PLAINTEXT_QUERY_ENGINE_FILTER_OPERATOR_H

#include "hegadb/plaintext_query_engine/Batch.h"
#include "hegadb/plaintext_query_engine/ExecutionContext.h"
#include "hegadb/plaintext_query_engine/Expr.h"
#include "hegadb/plaintext_query_engine/Mask.h"
#include "hegadb/plaintext_query_engine/Operator.h"
#include "hegadb/plaintext_query_engine/Result.h"
#include "hegadb/plaintext_query_engine/Schema.h"
#include "hegadb/plaintext_query_engine/Status.h"

#include <memory>
#include <variant>

namespace hegadb::plaintext {

class FilterOperator : public Operator {
public:
    FilterOperator(std::unique_ptr<Operator> child, Expr predicate, ExecutionContext const& context = { });
    FilterOperator(std::unique_ptr<Operator> child, Mask mask, ExecutionContext const& context = { });

    Status open() override;
    Result<std::optional<Batch>> next() override;
    void close() override;
    Schema const& outputSchema() const override;

private:
    std::unique_ptr<Operator> child_;
    std::variant<Expr, Mask> filter_;
    ExecutionContext context_;
    bool isOpen_ { false };
};

}

#endif // !PLAINTEXT_QUERY_ENGINE_FILTER_OPERATOR_H
