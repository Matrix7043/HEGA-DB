// Tests for the expression tree (step 5): the in-memory form of a WHERE
// clause. Nodes live in a std::variant; children are owned through
// std::unique_ptr (learncpp 22.5), so an Expr can be moved but not copied.

#include <hegadb/plaintext_query_engine/Expr.h>
#include <hegadb/plaintext_query_engine/Value.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>

using hegadb::plaintext::andExpr;
using hegadb::plaintext::cmp;
using hegadb::plaintext::col;
using hegadb::plaintext::ColumnRef;
using hegadb::plaintext::Comparison;
using hegadb::plaintext::ComparisonOp;
using hegadb::plaintext::Expr;
using hegadb::plaintext::lit;
using hegadb::plaintext::Literal;
using hegadb::plaintext::Logical;
using hegadb::plaintext::LogicalOp;
using hegadb::plaintext::Not;
using hegadb::plaintext::notExpr;
using hegadb::plaintext::orExpr;
using hegadb::plaintext::toString;
using hegadb::plaintext::Value;

namespace {

// ---------------------------------------------------------------------------
// Shape of the types. These fail at compile time, with the message below.
// ---------------------------------------------------------------------------

static_assert(std::is_same_v<decltype(Expr::node), std::variant<ColumnRef, Literal, Comparison, Logical, Not>>,
    "Expr::node must be std::variant<ColumnRef, Literal, Comparison, Logical, Not>, in that order");

static_assert(std::is_same_v<decltype(ColumnRef::table), std::optional<std::string>>,
    "ColumnRef::table must be std::optional<std::string> (no table = unqualified)");
static_assert(std::is_same_v<decltype(ColumnRef::name), std::string>, "ColumnRef::name must be std::string");
static_assert(std::is_same_v<decltype(Literal::value), Value>, "Literal::value must be a Value");

static_assert(std::is_same_v<decltype(Comparison::op), ComparisonOp>, "Comparison::op must be a ComparisonOp");
static_assert(std::is_same_v<decltype(Comparison::left), std::unique_ptr<Expr>>,
    "Comparison::left must be std::unique_ptr<Expr>");
static_assert(std::is_same_v<decltype(Comparison::right), std::unique_ptr<Expr>>,
    "Comparison::right must be std::unique_ptr<Expr>");
static_assert(std::is_same_v<decltype(Logical::op), LogicalOp>, "Logical::op must be a LogicalOp");
static_assert(std::is_same_v<decltype(Logical::left), std::unique_ptr<Expr>>,
    "Logical::left must be std::unique_ptr<Expr>");
static_assert(std::is_same_v<decltype(Logical::right), std::unique_ptr<Expr>>,
    "Logical::right must be std::unique_ptr<Expr>");
static_assert(std::is_same_v<decltype(Not::child), std::unique_ptr<Expr>>, "Not::child must be std::unique_ptr<Expr>");

// A tree owns its children, so copying one would need a deep copy nobody
// asked for. unique_ptr makes Expr move-only for free (learncpp 22.5).
static_assert(!std::is_copy_constructible_v<Expr>, "Expr must not be copyable (children are unique_ptr)");
static_assert(!std::is_copy_assignable_v<Expr>, "Expr must not be copy-assignable");
static_assert(std::is_nothrow_move_constructible_v<Expr>, "Expr must be movable without throwing");
static_assert(std::is_nothrow_move_assignable_v<Expr>, "Expr must be move-assignable without throwing");

// The engine owns its operator enums, like DataType (it depends on no other
// HEGA-DB module). The enumerator names match hegadb::operations::ComparisonOp.
static_assert(std::is_enum_v<ComparisonOp> && !std::is_convertible_v<ComparisonOp, int>,
    "ComparisonOp must be an enum class");
static_assert(std::is_enum_v<LogicalOp> && !std::is_convertible_v<LogicalOp, int>, "LogicalOp must be an enum class");

// Builders take their children BY VALUE and move them in (learncpp 22.4).
static_assert(std::is_same_v<decltype(col(std::declval<std::string>())), Expr>, "col(name) must return an Expr");
static_assert(std::is_same_v<decltype(col(std::declval<std::string>(), std::declval<std::string>())), Expr>,
    "col(table, name) must return an Expr");
static_assert(std::is_same_v<decltype(lit(std::declval<Value>())), Expr>, "lit(value) must return an Expr");
static_assert(std::is_same_v<decltype(cmp(ComparisonOp::EQ, std::declval<Expr>(), std::declval<Expr>())), Expr>,
    "cmp(op, left, right) must return an Expr");
static_assert(std::is_same_v<decltype(andExpr(std::declval<Expr>(), std::declval<Expr>())), Expr>,
    "andExpr(left, right) must return an Expr");
static_assert(std::is_same_v<decltype(orExpr(std::declval<Expr>(), std::declval<Expr>())), Expr>,
    "orExpr(left, right) must return an Expr");
static_assert(std::is_same_v<decltype(notExpr(std::declval<Expr>())), Expr>, "notExpr(child) must return an Expr");

static_assert(std::is_same_v<decltype(toString(ComparisonOp::EQ)), std::string>,
    "toString(ComparisonOp) must return std::string");
static_assert(std::is_same_v<decltype(toString(LogicalOp::And)), std::string>,
    "toString(LogicalOp) must return std::string");

// ---------------------------------------------------------------------------
// Helpers: check one node's shape, with a readable failure.
// ---------------------------------------------------------------------------

void expectColumnRef(Expr const& expr, std::optional<std::string> const& table, std::string const& name)
{
    ASSERT_TRUE(std::holds_alternative<ColumnRef>(expr.node)) << "expected a ColumnRef";
    ColumnRef const& ref = std::get<ColumnRef>(expr.node);
    EXPECT_EQ(ref.table, table);
    EXPECT_EQ(ref.name, name);
}

void expectLiteral(Expr const& expr, Value const& value)
{
    ASSERT_TRUE(std::holds_alternative<Literal>(expr.node)) << "expected a Literal";
    EXPECT_EQ(std::get<Literal>(expr.node).value, value);
}

} // namespace

// ---------------------------------------------------------------------------
// Leaves
// ---------------------------------------------------------------------------

TEST(ExprTest, ColBuildsAnUnqualifiedColumnRef)
{
    Expr const expr = col("age");

    expectColumnRef(expr, std::nullopt, "age");
}

TEST(ExprTest, ColWithTableBuildsAQualifiedColumnRef)
{
    Expr const expr = col("employees", "age");

    expectColumnRef(expr, std::string { "employees" }, "age");
}

TEST(ExprTest, LitKeepsTheValueAndItsType)
{
    // lit takes a Value, so the usual Value conversions apply: an int literal
    // becomes an Integer, a string literal a String.
    expectLiteral(lit(30), Value { std::int64_t { 30 } });
    expectLiteral(lit(2.5), Value { 2.5 });
    expectLiteral(lit("Sales"), Value { std::string { "Sales" } });
    expectLiteral(lit(true), Value { true });
}

// ---------------------------------------------------------------------------
// Inner nodes
// ---------------------------------------------------------------------------

TEST(ExprTest, CmpBuildsAComparisonThatOwnsBothOperands)
{
    Expr const expr = cmp(ComparisonOp::GTE, col("age"), lit(30));

    ASSERT_TRUE(std::holds_alternative<Comparison>(expr.node));
    Comparison const& comparison = std::get<Comparison>(expr.node);
    EXPECT_EQ(comparison.op, ComparisonOp::GTE);
    ASSERT_NE(comparison.left, nullptr);
    ASSERT_NE(comparison.right, nullptr);
    expectColumnRef(*comparison.left, std::nullopt, "age");
    expectLiteral(*comparison.right, Value { std::int64_t { 30 } });
}

TEST(ExprTest, AndExprAndOrExprBuildLogicalNodes)
{
    Expr const both = andExpr(cmp(ComparisonOp::GTE, col("age"), lit(30)), cmp(ComparisonOp::LTE, col("age"), lit(40)));
    Expr const either = orExpr(cmp(ComparisonOp::LT, col("age"), lit(30)), cmp(ComparisonOp::GT, col("age"), lit(40)));

    ASSERT_TRUE(std::holds_alternative<Logical>(both.node));
    Logical const& andNode = std::get<Logical>(both.node);
    EXPECT_EQ(andNode.op, LogicalOp::And);
    ASSERT_NE(andNode.left, nullptr);
    ASSERT_NE(andNode.right, nullptr);
    ASSERT_TRUE(std::holds_alternative<Comparison>(andNode.left->node));
    ASSERT_TRUE(std::holds_alternative<Comparison>(andNode.right->node));
    EXPECT_EQ(std::get<Comparison>(andNode.left->node).op, ComparisonOp::GTE);
    EXPECT_EQ(std::get<Comparison>(andNode.right->node).op, ComparisonOp::LTE);

    ASSERT_TRUE(std::holds_alternative<Logical>(either.node));
    EXPECT_EQ(std::get<Logical>(either.node).op, LogicalOp::Or);
}

TEST(ExprTest, NotExprBuildsANotNode)
{
    Expr const expr = notExpr(cmp(ComparisonOp::EQ, col("dept"), lit("Sales")));

    ASSERT_TRUE(std::holds_alternative<Not>(expr.node));
    Not const& notNode = std::get<Not>(expr.node);
    ASSERT_NE(notNode.child, nullptr);
    ASSERT_TRUE(std::holds_alternative<Comparison>(notNode.child->node));
    EXPECT_EQ(std::get<Comparison>(notNode.child->node).op, ComparisonOp::EQ);
}

TEST(ExprTest, TreesNestToAnyDepth)
{
    // NOT (age >= 30 AND (dept = 'Sales' OR dept = 'Marketing'))
    Expr const expr = notExpr(andExpr(cmp(ComparisonOp::GTE, col("age"), lit(30)),
        orExpr(cmp(ComparisonOp::EQ, col("dept"), lit("Sales")), cmp(ComparisonOp::EQ, col("dept"), lit("Marketing")))));

    Not const& top = std::get<Not>(expr.node);
    Logical const& andNode = std::get<Logical>(top.child->node);
    Logical const& orNode = std::get<Logical>(andNode.right->node);
    Comparison const& marketing = std::get<Comparison>(orNode.right->node);

    EXPECT_EQ(orNode.op, LogicalOp::Or);
    expectColumnRef(*marketing.left, std::nullopt, "dept");
    expectLiteral(*marketing.right, Value { std::string { "Marketing" } });
}

// ---------------------------------------------------------------------------
// Ownership (learncpp 22.4, 22.5)
// ---------------------------------------------------------------------------

TEST(ExprTest, MovingATreeHandsOverTheChildrenWithoutCopyingThem)
{
    Expr original = cmp(ComparisonOp::GT, col("age"), lit(30));
    Expr const* const leftBefore = std::get<Comparison>(original.node).left.get();

    Expr const moved = std::move(original);

    // Same child object, now owned by `moved`: only the pointer moved.
    EXPECT_EQ(std::get<Comparison>(moved.node).left.get(), leftBefore);
    expectColumnRef(*std::get<Comparison>(moved.node).left, std::nullopt, "age");
}

TEST(ExprTest, BuildersMoveTheirArgumentsIn)
{
    Expr left = col("age");
    Expr right = lit(30);

    Expr const expr = cmp(ComparisonOp::EQ, std::move(left), std::move(right));

    expectColumnRef(*std::get<Comparison>(expr.node).left, std::nullopt, "age");
    expectLiteral(*std::get<Comparison>(expr.node).right, Value { std::int64_t { 30 } });
}

// ---------------------------------------------------------------------------
// Text form of the operators (for error and test messages)
// ---------------------------------------------------------------------------

TEST(ExprTest, ComparisonOpPrintsAsItsSqlSymbol)
{
    EXPECT_EQ(toString(ComparisonOp::EQ), "=");
    EXPECT_EQ(toString(ComparisonOp::NEQ), "!=");
    EXPECT_EQ(toString(ComparisonOp::LT), "<");
    EXPECT_EQ(toString(ComparisonOp::GT), ">");
    EXPECT_EQ(toString(ComparisonOp::LTE), "<=");
    EXPECT_EQ(toString(ComparisonOp::GTE), ">=");
}

TEST(ExprTest, LogicalOpPrintsAsItsSqlKeyword)
{
    EXPECT_EQ(toString(LogicalOp::And), "AND");
    EXPECT_EQ(toString(LogicalOp::Or), "OR");
}
