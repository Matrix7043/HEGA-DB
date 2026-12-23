#include "hegadb/plaintext_query_engine/DataType.h"
#include <hegadb/plaintext_query_engine/Expr.h>

#include <memory>
#include <type_traits>
#include <utility>
#include <variant>

namespace hegadb::plaintext {

namespace {

template<typename T>
inline constexpr bool alwaysFalse = false;

std::unique_ptr<Expr> cloneChild(std::unique_ptr<Expr> const& ptr)
{
    return ptr ? std::make_unique<Expr>(clone(*ptr)) : nullptr;
}

}

Expr col(std::string name)
{
    return Expr { .node = ColumnRef { .table = std::nullopt, .name = std::move(name) } };
}

Expr col(std::string table, std::string name)
{
    return Expr { .node = ColumnRef { .table = std::move(table), .name = std::move(name) } };
}

Expr lit(Value value)
{
    return Expr { .node = Literal { .value = std::move(value) } };
}

Expr cmp(ComparisonOp op, Expr left, Expr right)
{
    return Expr {
        .node = Comparison {
            .op = op,
            .left = std::make_unique<Expr>(std::move(left)),
            .right = std::make_unique<Expr>(std::move(right)) }
    };
}

Expr andExpr(Expr left, Expr right)
{
    return Expr {
        .node = Logical {
            .op = LogicalOp::And,
            .left = std::make_unique<Expr>(std::move(left)),
            .right = std::make_unique<Expr>(std::move(right)) }
    };
}

Expr orExpr(Expr left, Expr right)
{
    return Expr {
        .node = Logical {
            .op = LogicalOp::Or,
            .left = std::make_unique<Expr>(std::move(left)),
            .right = std::make_unique<Expr>(std::move(right)) }
    };
}

Expr notExpr(Expr child)
{
    return Expr { .node = Not { .child = std::make_unique<Expr>(std::move(child)) } };
}

std::string toString(ComparisonOp op)
{
    switch (op) {
    case ComparisonOp::EQ:
        return "=";
    case ComparisonOp::GT:
        return ">";
    case ComparisonOp::LT:
        return "<";
    case ComparisonOp::GTE:
        return ">=";
    case ComparisonOp::LTE:
        return "<=";
    case ComparisonOp::NEQ:
        return "!=";
    }
    return "unknown";
}

std::string toString(LogicalOp op)
{
    switch (op) {
    case LogicalOp::And:
        return "AND";
    case LogicalOp::Or:
        return "OR";
    }
    return "unknown";
}

bool isOrdered(ComparisonOp op)
{
    return !(op == ComparisonOp::EQ || op == ComparisonOp::NEQ);
}

ComparisonOp invert(ComparisonOp op)
{
    switch (op) {
    case ComparisonOp::EQ:
        return ComparisonOp::EQ;
    case ComparisonOp::GT:
        return ComparisonOp::LT;
    case ComparisonOp::LT:
        return ComparisonOp::GT;
    case ComparisonOp::GTE:
        return ComparisonOp::LTE;
    case ComparisonOp::LTE:
        return ComparisonOp::GTE;
    case ComparisonOp::NEQ:
        return ComparisonOp::NEQ;
    }
    return ComparisonOp::NEQ;
}

bool isComparable(DataType type1, DataType type2)
{
    if (type1 == type2) {
        return true;
    }
    return (type1 == DataType::Integer && type2 == DataType::Float)
        || (type1 == DataType::Float && type2 == DataType::Integer);
}

bool isComparable(ComparisonOp op, DataType type1, DataType type2)
{
    if (!isComparable(type1, type2)) {
        return false;
    }
    if (type1 == DataType::Boolean && isOrdered(op)) {
        return false;
    }
    return true;
}

Expr clone(Expr const& expr)
{
    using Node = decltype(expr.node);
    return Expr {
        .node = std::visit([](auto const& node) -> Node {
            using T = std::decay_t<decltype(node)>;
            if constexpr (std::is_same_v<T, ColumnRef>) {
                return node;
            } else if constexpr (std::is_same_v<T, Literal>) {
                return node;
            } else if constexpr (std::is_same_v<T, Comparison> || std::is_same_v<T, Logical>) {
                return T { node.op, cloneChild(node.left), cloneChild(node.right) };
            } else if constexpr (std::is_same_v<T, Not>) {
                return Not { cloneChild(node.child) };
            } else {
                static_assert(alwaysFalse<T>, "typeError: unknown expr type in clone");
            }
        },
            expr.node)
    };
}

}
