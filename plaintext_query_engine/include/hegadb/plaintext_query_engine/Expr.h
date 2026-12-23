#ifndef PLAINTEXT_QUERY_ENGINE_EXPR_H
#define PLAINTEXT_QUERY_ENGINE_EXPR_H

#include "hegadb/plaintext_query_engine/DataType.h"
#include "hegadb/plaintext_query_engine/Value.h"

#include <memory>
#include <optional>
#include <string>
#include <variant>

namespace hegadb::plaintext {

enum class ComparisonOp {
    EQ,
    NEQ,
    LT,
    GT,
    LTE,
    GTE
};

enum class LogicalOp {
    And,
    Or
};

std::string toString(ComparisonOp op);
bool isOrdered(ComparisonOp op);
ComparisonOp invert(ComparisonOp op);
bool isComparable(ComparisonOp op, DataType type1, DataType type2);
bool isComparable(DataType type1, DataType type2);

std::string toString(LogicalOp op);

struct Expr;

struct ColumnRef {
    std::optional<std::string> table;
    std::string name;
};

struct Literal {
    Value value;
};

struct Comparison {
    ComparisonOp op;
    std::unique_ptr<Expr> left;
    std::unique_ptr<Expr> right;
};

struct Logical {
    LogicalOp op;
    std::unique_ptr<Expr> left;
    std::unique_ptr<Expr> right;
};

struct Not {
    std::unique_ptr<Expr> child;
};

struct Expr {
    std::variant<ColumnRef, Literal, Comparison, Logical, Not> node;
};

Expr col(std::string name);
Expr col(std::string table, std::string name);
Expr lit(Value value);
Expr cmp(ComparisonOp op, Expr left, Expr right);
Expr andExpr(Expr left, Expr right);
Expr orExpr(Expr left, Expr right);
Expr notExpr(Expr child);
Expr clone(Expr const& expr);

}

#endif // !PLAINTEXT_QUERY_ENGINE_EXPR_H
