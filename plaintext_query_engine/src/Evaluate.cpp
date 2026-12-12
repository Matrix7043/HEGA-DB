#include <hegadb/plaintext_query_engine/Column.h>
#include <hegadb/plaintext_query_engine/DataType.h>
#include <hegadb/plaintext_query_engine/Evaluate.h>
#include <hegadb/plaintext_query_engine/Status.h>
#include <hegadb/plaintext_query_engine/StatusMacros.h>
#include <hegadb/plaintext_query_engine/Value.h>

#include <cstddef>
#include <format>
#include <functional>
#include <type_traits>
#include <utility>
#include <variant>

namespace hegadb::plaintext {

namespace {

template<typename T>
inline constexpr bool alwaysFalse = false;

// Precondition: isComparable(op, typeOf(value1), typeOf(value2)) was checked.
template<typename Cmp>
bool compareValues(Value const& value1, Value const& value2, Cmp cmp)
{
    auto const t1 = typeOf(value1);
    auto const t2 = typeOf(value2);
    if ((t1 == DataType::Float && t2 == DataType::Integer)
        || (t2 == DataType::Float && t1 == DataType::Integer)) {
        return cmp(numericAsDouble(value1), numericAsDouble(value2));
    }
    return cmp(value1, value2);
}

template<typename Cmp>
Result<Mask> compareOp(Value const& value, ComparisonOp op, Column const* column, std::string const& colName, Cmp cmp)
{
    if (!isComparable(op, column->type(), typeOf(value))) {
        return Status::typeMismatch(
            std::format("incompatible: column '{}' type '{}' and literal type '{}'",
                colName, toString(column->type()), toString(typeOf(value))));
    }

    auto size = column->size();
    auto const& values = column->values();

    Mask result(size, false);
    for (std::size_t i = 0; i < size; i++) {
        result[i] = cmp(values[i], value);
    }
    return result;
}

template<typename Cmp>
Result<Mask> compareOp(Column const* column1, std::string const& col1Name, Column const* column2, std::string const& col2Name, ComparisonOp op, Cmp cmp)
{

    if (!isComparable(op, column1->type(), column2->type())) {
        return Status::typeMismatch(
            std::format("incompatible: column '{}' type '{}' and column '{}' type '{}'",
                col1Name, toString(column1->type()), col2Name, toString(column2->type())));
    }

    auto size = column1->size();
    auto const& values1 = column1->values();
    auto const& values2 = column2->values();

    Mask result(size, false);
    for (std::size_t i = 0; i < size; i++) {
        result[i] = cmp(values1[i], values2[i]);
    }
    return result;
}

template<typename Cmp>
Result<Mask> compareOp(Literal const& left, Literal const& right, ComparisonOp op, std::size_t rowCount, Cmp cmp)
{
    auto const& lv = left.value;
    auto const& rv = right.value;

    if (!isComparable(op, typeOf(lv), typeOf(rv))) {
        return Status::typeMismatch(std::format("incompatible literal types '{}' and '{}' for comparison",
            toString(typeOf(lv)), toString(typeOf(rv))));
    }

    return Mask(rowCount, cmp(lv, rv));
}

template<typename... Args>
Result<Mask> compareOpDispatcher(ComparisonOp op, Args&&... args)
{
    auto makeCmp = [](auto cmp) {
        return [cmp](Value const& x, Value const& y) {
            return compareValues(x, y, cmp);
        };
    };

    switch (op) {
    case ComparisonOp::EQ:
        return compareOp(std::forward<Args>(args)..., makeCmp(std::equal_to<> { }));
    case ComparisonOp::GT:
        return compareOp(std::forward<Args>(args)..., makeCmp(std::greater<> { }));
    case ComparisonOp::LT:
        return compareOp(std::forward<Args>(args)..., makeCmp(std::less<> { }));
    case ComparisonOp::GTE:
        return compareOp(std::forward<Args>(args)..., makeCmp(std::greater_equal<> { }));
    case ComparisonOp::LTE:
        return compareOp(std::forward<Args>(args)..., makeCmp(std::less_equal<> { }));
    case ComparisonOp::NEQ:
        return compareOp(std::forward<Args>(args)..., makeCmp(std::not_equal_to<> { }));
    }
    return Status::invalidArgument("unknown comparison operator");
}

// checks the if the column has the table alias and belongs to the table
Result<Column const*> checkColumn(ColumnRef const& column, Table const& table)
{
    if (column.table.has_value() && column.table.value() != table.name()) {
        return Status::notFound(std::format("table '{}' (of column '{}') is not the table being filtered, '{}'", column.table.value(), column.name, table.name()));
    }
    return table.column(column.name); // returns column if present or error status if not
}

// col - op - lit, right side literal parser
Result<Mask> compareLitAndCol(ComparisonOp op, Literal const& literal, Expr const& expr, Table const& table)
{
    auto const& value = literal.value;
    if (std::holds_alternative<ColumnRef>(expr.node)) {

        auto const& columnRef = std::get<ColumnRef>(expr.node);
        PQE_ASSIGN_OR_RETURN(auto col, checkColumn(columnRef, table));

        return compareOpDispatcher(op, value, op, col, columnRef.name);
    }
    return Status::invalidArgument("literal can only be compared with ColumnRef or Literal");
}

Result<Mask> compareCols(ComparisonOp op, ColumnRef const& left, ColumnRef const& right, Table const& table)
{

    PQE_ASSIGN_OR_RETURN(auto leftCol, checkColumn(left, table));
    PQE_ASSIGN_OR_RETURN(auto rightCol, checkColumn(right, table));

    return compareOpDispatcher(op, leftCol, left.name, rightCol, right.name, op);
}

}

Result<Mask> evaluate(Expr const& expr, Table const& table)
{
    return std::visit(
        [&table](auto const& node) -> Result<Mask> {
            using T = std::decay_t<decltype(node)>;
            if constexpr (std::is_same_v<T, Literal>) {

                return Status::invalidArgument("a " + toString(typeOf(node.value)) + " literal is not a predicate");

            } else if constexpr (std::is_same_v<T, ColumnRef>) {

                return Status::invalidArgument("expression cannot be a bare column '" + node.name + "'");

            } else if constexpr (std::is_same_v<T, Comparison>) {

                if (node.left == nullptr || node.right == nullptr) {
                    return Status::invalidArgument("left or/and right expr pointer must not be nullptr in comparison expr");
                }
                auto const& left = *node.left;
                auto const& right = *node.right;

                auto leftLiteral = std::holds_alternative<Literal>(left.node);
                auto rightLiteral = std::holds_alternative<Literal>(right.node);

                if (leftLiteral && rightLiteral) {
                    return compareOpDispatcher(node.op, std::get<Literal>(left.node), std::get<Literal>(right.node), node.op, table.rowCount());
                } else if (leftLiteral) {
                    return compareLitAndCol(invert(node.op), std::get<Literal>(left.node), right, table);
                } else if (rightLiteral) {
                    return compareLitAndCol(node.op, std::get<Literal>(right.node), left, table);
                } else if (std::holds_alternative<ColumnRef>(left.node) && std::holds_alternative<ColumnRef>(right.node)) {
                    return compareCols(node.op, std::get<ColumnRef>(left.node), std::get<ColumnRef>(right.node), table);
                }

                return Status::invalidArgument("incompatible left/right comparison expr");

            } else if constexpr (std::is_same_v<T, Logical>) {

                if (node.left == nullptr || node.right == nullptr) {
                    return Status::invalidArgument("left or/and right expr pointer must not be nullptr in logical expr");
                }

                auto left = evaluate(*node.left, table);
                auto right = evaluate(*node.right, table);

                if (!left.ok() || !right.ok()) {
                    return left.ok() ? right.status() : left.status(); // L to R parsing, hence left status is returned first
                }

                switch (node.op) {
                case LogicalOp::And:
                    return andMasks(left.value(), right.value());
                case LogicalOp::Or:
                    return orMasks(left.value(), right.value());
                }

                return Status::internal("unknown logical operator");

            } else if constexpr (std::is_same_v<T, Not>) {

                if (node.child == nullptr) {
                    return Status::invalidArgument("child expr pointer must not be nullptr in not expr");
                }

                PQE_ASSIGN_OR_RETURN(auto result, evaluate(*node.child, table));
                return notMask(result);

            } else {
                static_assert(alwaysFalse<T>, "evaluate: alternative of 'Expr' not handled");
                return Mask(table.rowCount(), false);
            }
        },
        expr.node);
}

}
