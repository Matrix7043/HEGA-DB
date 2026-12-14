#ifndef PLAINTEXT_QUERY_ENGINE_FILTER_OPERATOR_H
#define PLAINTEXT_QUERY_ENGINE_FILTER_OPERATOR_H

#include "hegadb/plaintext_query_engine/Expr.h"
#include "hegadb/plaintext_query_engine/Mask.h"
#include "hegadb/plaintext_query_engine/Operator.h"

#include <cstddef>
#include <memory>
#include <variant>

namespace hegadb::plaintext {

class FilterOperator {
public:
    FilterOperator(std::unique_ptr<Operator> child, Expr predicate);
    FilterOperator(std::unique_ptr<Operator> child, Mask mask);

private:
    std::unique_ptr<Operator> child_;
    std::variant<Expr, Mask> filter_;
    std::size_t offset_;
};

}

#endif // !PLAINTEXT_QUERY_ENGINE_FILTER_OPERATOR_H
