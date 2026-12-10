#include <hegadb/plaintext_query_engine/Expr.h>

#include <memory>
#include <utility>

namespace hegadb::plaintext {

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
    return Expr { .node = Literal { .value = value } };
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

}
