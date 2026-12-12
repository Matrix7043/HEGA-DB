// Tests for the evaluator (step 5): an expression plus a table gives a Mask,
// one flag per row. Comparisons follow the type rules in docs/interface.md
// ("Which comparisons are allowed"); anything else returns a Status.

#include "fixtures.h"

#include <hegadb/plaintext_query_engine/DataType.h>
#include <hegadb/plaintext_query_engine/Evaluate.h>
#include <hegadb/plaintext_query_engine/Expr.h>
#include <hegadb/plaintext_query_engine/Mask.h>
#include <hegadb/plaintext_query_engine/Result.h>
#include <hegadb/plaintext_query_engine/Status.h>
#include <hegadb/plaintext_query_engine/Table.h>
#include <hegadb/plaintext_query_engine/Value.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

using hegadb::plaintext::andExpr;
using hegadb::plaintext::cmp;
using hegadb::plaintext::col;
using hegadb::plaintext::ComparisonOp;
using hegadb::plaintext::DataType;
using hegadb::plaintext::evaluate;
using hegadb::plaintext::Expr;
using hegadb::plaintext::lit;
using hegadb::plaintext::Literal;
using hegadb::plaintext::Logical;
using hegadb::plaintext::LogicalOp;
using hegadb::plaintext::Mask;
using hegadb::plaintext::Not;
using hegadb::plaintext::notExpr;
using hegadb::plaintext::orExpr;
using hegadb::plaintext::Result;
using hegadb::plaintext::StatusCode;
using hegadb::plaintext::Table;
using hegadb::plaintext::Value;
namespace fixtures = hegadb::plaintext::fixtures;

namespace {

static_assert(std::is_same_v<decltype(evaluate(std::declval<Expr const&>(), std::declval<Table const&>())), Result<Mask>>,
    "evaluate must take (Expr const&, Table const&) and return Result<Mask>");

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

// A mask of `rows` rows with the given 1-based ids set. The fixtures number
// their rows 1, 2, 3, ... so `idsMask(10, {2, 3})` reads like the known answers.
Mask idsMask(std::size_t rows, std::initializer_list<std::size_t> ids)
{
    Mask mask(rows, 0);
    for (std::size_t id : ids) {
        mask.at(id - 1) = 1;
    }
    return mask;
}

// The mask, or an empty one plus a test failure when evaluate failed.
Mask evalOk(Expr const& expr, Table const& table)
{
    Result<Mask> const result = evaluate(expr, table);
    EXPECT_TRUE(result.ok()) << "evaluate failed: " << result.status().message();
    if (!result.ok()) {
        return Mask {};
    }
    return result.value();
}

// The status code of a failed evaluation (Ok, with a test failure, if it worked).
StatusCode evalError(Expr const& expr, Table const& table)
{
    Result<Mask> const result = evaluate(expr, table);
    EXPECT_FALSE(result.ok()) << "evaluate should have failed";
    return result.status().code();
}

Expr age(ComparisonOp op, std::int64_t years)
{
    return cmp(op, col("age"), lit(years));
}

// t(a Boolean, b Boolean): the four rows of a two-input truth table.
//   row 1: false false
//   row 2: false true
//   row 3: true  false
//   row 4: true  true
Table truthTable()
{
    Table table { "t", fixtures::makeSchema({ { "a", DataType::Boolean }, { "b", DataType::Boolean } }) };
    fixtures::appendRows(table, { { false, false }, { false, true }, { true, false }, { true, true } });
    return table;
}

Expr isTrue(std::string const& column)
{
    return cmp(ComparisonOp::EQ, col(column), lit(true));
}

// pairs(x Integer, y Float): for column-against-column comparisons.
Table pairsTable()
{
    Table table { "pairs", fixtures::makeSchema({ { "x", DataType::Integer }, { "y", DataType::Float } }) };
    fixtures::appendRows(table, { { 1, 1.0 }, { 2, 2.5 }, { 3, 2.0 } });
    return table;
}

} // namespace

// ---------------------------------------------------------------------------
// The six comparisons, on employees.age (fixtures.h)
//   ages by id: 34 28 45 23 39 31 52 26 30 41
// ---------------------------------------------------------------------------

TEST(EvaluateTest, EqualSelectsMatchingRows)
{
    EXPECT_EQ(evalOk(age(ComparisonOp::EQ, 30), fixtures::employeesTable()), idsMask(10, { 9 }));
}

TEST(EvaluateTest, NotEqualSelectsTheOtherRows)
{
    EXPECT_EQ(evalOk(age(ComparisonOp::NEQ, 30), fixtures::employeesTable()),
        idsMask(10, { 1, 2, 3, 4, 5, 6, 7, 8, 10 }));
}

TEST(EvaluateTest, LessThan)
{
    EXPECT_EQ(evalOk(age(ComparisonOp::LT, 30), fixtures::employeesTable()), idsMask(10, { 2, 4, 8 }));
}

TEST(EvaluateTest, GreaterThan)
{
    EXPECT_EQ(evalOk(age(ComparisonOp::GT, 30), fixtures::employeesTable()), idsMask(10, { 1, 3, 5, 6, 7, 10 }));
}

TEST(EvaluateTest, LessThanOrEqualIncludesTheBoundary)
{
    EXPECT_EQ(evalOk(age(ComparisonOp::LTE, 30), fixtures::employeesTable()), idsMask(10, { 2, 4, 8, 9 }));
}

TEST(EvaluateTest, GreaterThanOrEqualIncludesTheBoundary)
{
    EXPECT_EQ(evalOk(age(ComparisonOp::GTE, 30), fixtures::employeesTable()), idsMask(10, { 1, 3, 5, 6, 7, 9, 10 }));
}

TEST(EvaluateTest, RangeOnEmployees)
{
    // 34, 39, 31, 30 are in [30, 40].
    Expr const range = andExpr(age(ComparisonOp::GTE, 30), age(ComparisonOp::LTE, 40));

    EXPECT_EQ(evalOk(range, fixtures::employeesTable()), idsMask(10, { 1, 5, 6, 9 }));
}

// ---------------------------------------------------------------------------
// Report Table 4.2: age >= 30 AND age <= 40 on reportEmployees
// ---------------------------------------------------------------------------

TEST(EvaluateTest, ReportTable42EachColumn)
{
    Table const employees = fixtures::reportEmployeesTable();

    //                                                  id: 1  2  3  4  5  6  7  8  9  10
    EXPECT_EQ(evalOk(age(ComparisonOp::GTE, 30), employees), (Mask { 0, 1, 1, 1, 0, 1, 0, 1, 0, 1 }));
    EXPECT_EQ(evalOk(age(ComparisonOp::LTE, 40), employees), (Mask { 1, 1, 1, 0, 1, 1, 1, 0, 1, 1 }));
    EXPECT_EQ(evalOk(andExpr(age(ComparisonOp::GTE, 30), age(ComparisonOp::LTE, 40)), employees),
        (Mask { 0, 1, 1, 0, 0, 1, 0, 0, 0, 1 }));
}

TEST(EvaluateTest, ReportTable42ReturnsRows2_3_6_10)
{
    Mask const mask = evalOk(andExpr(age(ComparisonOp::GTE, 30), age(ComparisonOp::LTE, 40)),
        fixtures::reportEmployeesTable());

    EXPECT_EQ(mask, idsMask(fixtures::kReportEmployeesRows, { 2, 3, 6, 10 }));
    EXPECT_EQ(hegadb::plaintext::countSet(mask), 4u);
}

// ---------------------------------------------------------------------------
// Truth tables (rows: FF, FT, TF, TT)
// ---------------------------------------------------------------------------

TEST(EvaluateTest, AndTruthTable)
{
    EXPECT_EQ(evalOk(andExpr(isTrue("a"), isTrue("b")), truthTable()), (Mask { 0, 0, 0, 1 }));
}

TEST(EvaluateTest, OrTruthTable)
{
    EXPECT_EQ(evalOk(orExpr(isTrue("a"), isTrue("b")), truthTable()), (Mask { 0, 1, 1, 1 }));
}

TEST(EvaluateTest, NotTruthTable)
{
    EXPECT_EQ(evalOk(notExpr(isTrue("a")), truthTable()), (Mask { 1, 1, 0, 0 }));
    EXPECT_EQ(evalOk(notExpr(isTrue("b")), truthTable()), (Mask { 1, 0, 1, 0 }));
}

TEST(EvaluateTest, DoubleNegationIsTheOriginal)
{
    EXPECT_EQ(evalOk(notExpr(notExpr(isTrue("a"))), truthTable()), (Mask { 0, 0, 1, 1 }));
}

TEST(EvaluateTest, DeMorgan)
{
    Table const t = truthTable();

    // NOT (a AND b) = (NOT a) OR (NOT b)
    EXPECT_EQ(evalOk(notExpr(andExpr(isTrue("a"), isTrue("b"))), t),
        evalOk(orExpr(notExpr(isTrue("a")), notExpr(isTrue("b"))), t));
    // NOT (a OR b) = (NOT a) AND (NOT b)
    EXPECT_EQ(evalOk(notExpr(orExpr(isTrue("a"), isTrue("b"))), t),
        evalOk(andExpr(notExpr(isTrue("a")), notExpr(isTrue("b"))), t));
}

TEST(EvaluateTest, NotOfTheReportRangeIsItsComplement)
{
    Mask const outside = evalOk(notExpr(andExpr(age(ComparisonOp::GTE, 30), age(ComparisonOp::LTE, 40))),
        fixtures::reportEmployeesTable());

    EXPECT_EQ(outside, idsMask(10, { 1, 4, 5, 7, 8, 9 }));
}

// ---------------------------------------------------------------------------
// Operands: literal on either side, column against column, literal against
// literal
// ---------------------------------------------------------------------------

TEST(EvaluateTest, LiteralOnTheLeftWorks)
{
    // 30 < age  is the same filter as  age > 30
    Expr const flipped = cmp(ComparisonOp::LT, lit(30), col("age"));

    EXPECT_EQ(evalOk(flipped, fixtures::employeesTable()), idsMask(10, { 1, 3, 5, 6, 7, 10 }));
}

TEST(EvaluateTest, ColumnAgainstColumnComparesRowByRow)
{
    Table const pairs = pairsTable(); // (1, 1.0) (2, 2.5) (3, 2.0)

    EXPECT_EQ(evalOk(cmp(ComparisonOp::EQ, col("x"), col("y")), pairs), (Mask { 1, 0, 0 }));
    EXPECT_EQ(evalOk(cmp(ComparisonOp::LT, col("x"), col("y")), pairs), (Mask { 0, 1, 0 }));
    EXPECT_EQ(evalOk(cmp(ComparisonOp::GT, col("x"), col("y")), pairs), (Mask { 0, 0, 1 }));
}

TEST(EvaluateTest, LiteralAgainstLiteralIsBroadcastToEveryRow)
{
    Table const employees = fixtures::employeesTable();

    EXPECT_EQ(evalOk(cmp(ComparisonOp::EQ, lit(1), lit(1)), employees), Mask(10, 1));
    EXPECT_EQ(evalOk(cmp(ComparisonOp::EQ, lit(1), lit(2)), employees), Mask(10, 0));
}

TEST(EvaluateTest, QualifiedColumnMatchingTheTableWorks)
{
    Expr const expr = cmp(ComparisonOp::EQ, col("employees", "age"), lit(30));

    EXPECT_EQ(evalOk(expr, fixtures::employeesTable()), idsMask(10, { 9 }));
}

TEST(EvaluateTest, MaskHasOneZeroOrOneFlagPerRow)
{
    Mask const mask = evalOk(age(ComparisonOp::GT, 30), fixtures::employeesTable());

    ASSERT_EQ(mask.size(), fixtures::kEmployeesRows);
    for (std::uint8_t flag : mask) {
        EXPECT_TRUE(flag == 0 || flag == 1) << "mask flags must be exactly 0 or 1, got " << int { flag };
    }
}

TEST(EvaluateTest, EmptyTableGivesAnEmptyMask)
{
    Table const empty { "empty", fixtures::makeSchema({ { "age", DataType::Integer } }) };

    EXPECT_EQ(evalOk(age(ComparisonOp::GT, 30), empty), Mask {});
}

// ---------------------------------------------------------------------------
// The type rules, by data type (docs/interface.md, "The rules")
// ---------------------------------------------------------------------------

TEST(EvaluateTest, FloatColumnAgainstIntegerLiteralComparesAsDouble)
{
    // Rule 2. salary is Float, 100000 is Integer.
    Table const employees = fixtures::employeesTable();

    EXPECT_EQ(evalOk(cmp(ComparisonOp::GTE, col("salary"), lit(100000)), employees), idsMask(10, { 3, 7 }));
    EXPECT_EQ(evalOk(cmp(ComparisonOp::EQ, col("salary"), lit(51000.5)), employees), idsMask(10, { 8 }));
}

TEST(EvaluateTest, IntegerWithIntegerIsExactBeyondTwoToThe53)
{
    // Rule 1. As doubles these two would be equal.
    Table table { "big", fixtures::makeSchema({ { "n", DataType::Integer } }) };
    fixtures::appendRows(table, { { std::int64_t { 9007199254740993 } } });

    EXPECT_EQ(evalOk(cmp(ComparisonOp::EQ, col("n"), lit(std::int64_t { 9007199254740992 })), table), (Mask { 0 }));
    EXPECT_EQ(evalOk(cmp(ComparisonOp::GT, col("n"), lit(std::int64_t { 9007199254740992 })), table), (Mask { 1 }));
}

TEST(EvaluateTest, StringsCompareByteWiseAndCaseSensitively)
{
    // Rule 3. dept by id: Engineering Marketing Engineering Sales Engineering
    //                     Sales Management Marketing Sales Engineering
    Table const employees = fixtures::employeesTable();

    EXPECT_EQ(evalOk(cmp(ComparisonOp::EQ, col("dept"), lit("Engineering")), employees), idsMask(10, { 1, 3, 5, 10 }));
    EXPECT_EQ(evalOk(cmp(ComparisonOp::EQ, col("dept"), lit("engineering")), employees), Mask(10, 0));
    EXPECT_EQ(evalOk(cmp(ComparisonOp::LT, col("dept"), lit("M")), employees), idsMask(10, { 1, 3, 5, 10 }));
}

TEST(EvaluateTest, BooleansSupportEqualAndNotEqual)
{
    // Rule 5. users.active by id: true false true true
    Table const users = fixtures::usersTable();

    EXPECT_EQ(evalOk(cmp(ComparisonOp::EQ, col("active"), lit(true)), users), idsMask(4, { 1, 3, 4 }));
    EXPECT_EQ(evalOk(cmp(ComparisonOp::NEQ, col("active"), lit(true)), users), idsMask(4, { 2 }));
}

TEST(EvaluateTest, NaNEqualsNothingNotEvenItself)
{
    // Rule 7. Row 2 holds NaN.
    Table table { "f", fixtures::makeSchema({ { "x", DataType::Float } }) };
    fixtures::appendRows(table, { { 1.0 }, { std::numeric_limits<double>::quiet_NaN() } });

    EXPECT_EQ(evalOk(cmp(ComparisonOp::EQ, col("x"), col("x")), table), (Mask { 1, 0 }));
    EXPECT_EQ(evalOk(cmp(ComparisonOp::NEQ, col("x"), col("x")), table), (Mask { 0, 1 }));
    EXPECT_EQ(evalOk(cmp(ComparisonOp::GTE, col("x"), lit(0.0)), table), (Mask { 1, 0 }));
}

// ---------------------------------------------------------------------------
// Type errors return TypeMismatch (never a crash, never a conversion)
// ---------------------------------------------------------------------------

TEST(EvaluateTest, StringAgainstNumberIsATypeError)
{
    // Rule 4, both directions.
    Table const employees = fixtures::employeesTable();

    EXPECT_EQ(evalError(cmp(ComparisonOp::EQ, col("age"), lit("30")), employees), StatusCode::TypeMismatch);
    EXPECT_EQ(evalError(cmp(ComparisonOp::LT, col("dept"), lit(30)), employees), StatusCode::TypeMismatch);
    EXPECT_EQ(evalError(cmp(ComparisonOp::EQ, col("salary"), col("dept")), employees), StatusCode::TypeMismatch);
}

TEST(EvaluateTest, BooleanAgainstAnyOtherTypeIsATypeError)
{
    // Rule 5: true is not 1.
    Table const users = fixtures::usersTable();

    EXPECT_EQ(evalError(cmp(ComparisonOp::EQ, col("active"), lit(1)), users), StatusCode::TypeMismatch);
    EXPECT_EQ(evalError(cmp(ComparisonOp::EQ, col("active"), lit(1.0)), users), StatusCode::TypeMismatch);
    EXPECT_EQ(evalError(cmp(ComparisonOp::EQ, col("name"), lit(true)), users), StatusCode::TypeMismatch);
}

TEST(EvaluateTest, OrderingBooleansIsATypeError)
{
    // Rule 5: only = and != are defined on Booleans.
    Table const users = fixtures::usersTable();

    for (ComparisonOp op : { ComparisonOp::LT, ComparisonOp::GT, ComparisonOp::LTE, ComparisonOp::GTE }) {
        EXPECT_EQ(evalError(cmp(op, col("active"), lit(true)), users), StatusCode::TypeMismatch)
            << "operator " << hegadb::plaintext::toString(op);
    }
}

TEST(EvaluateTest, TypeErrorInsideAndOrNotIsPassedUp)
{
    Table const employees = fixtures::employeesTable();
    auto bad = [] { return cmp(ComparisonOp::EQ, col("age"), lit("x")); };

    EXPECT_EQ(evalError(andExpr(age(ComparisonOp::GT, 30), bad()), employees), StatusCode::TypeMismatch);
    EXPECT_EQ(evalError(andExpr(bad(), age(ComparisonOp::GT, 30)), employees), StatusCode::TypeMismatch);
    EXPECT_EQ(evalError(orExpr(age(ComparisonOp::GT, 30), bad()), employees), StatusCode::TypeMismatch);
    EXPECT_EQ(evalError(notExpr(bad()), employees), StatusCode::TypeMismatch);
}

TEST(EvaluateTest, TypeErrorIsReportedEvenWhenTheOtherSideMatchesNoRow)
{
    // No short-circuit on data: a wrong query is wrong whatever the rows hold.
    Expr const expr = andExpr(age(ComparisonOp::GT, 1000), cmp(ComparisonOp::EQ, col("age"), lit("x")));

    EXPECT_EQ(evalError(expr, fixtures::employeesTable()), StatusCode::TypeMismatch);
}

TEST(EvaluateTest, TypeErrorIsReportedOnAnEmptyTable)
{
    // Types are known from the schema and the literal, not from the rows.
    Table const empty { "empty", fixtures::makeSchema({ { "age", DataType::Integer } }) };

    EXPECT_EQ(evalError(cmp(ComparisonOp::EQ, col("age"), lit("x")), empty), StatusCode::TypeMismatch);
}

TEST(EvaluateTest, TypeErrorMessageNamesTheColumnButNotTheValue)
{
    // docs/interface.md, Errors > Messages: names yes, values never. A literal
    // is a value: it may be private data typed into the query.
    Result<Mask> const result = evaluate(cmp(ComparisonOp::EQ, col("age"), lit("hunter2")), fixtures::employeesTable());

    ASSERT_FALSE(result.ok());
    EXPECT_NE(result.status().message().find("age"), std::string::npos)
        << "message should name the column, got: " << result.status().message();
    EXPECT_EQ(result.status().message().find("hunter2"), std::string::npos)
        << "message must not contain the literal, got: " << result.status().message();
}

// ---------------------------------------------------------------------------
// Unknown columns: NotFound
// ---------------------------------------------------------------------------

TEST(EvaluateTest, UnknownColumnIsNotFound)
{
    Result<Mask> const result = evaluate(cmp(ComparisonOp::EQ, col("height"), lit(180)), fixtures::employeesTable());

    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::NotFound);
    EXPECT_NE(result.status().message().find("height"), std::string::npos)
        << "message should name the missing column, got: " << result.status().message();
}

TEST(EvaluateTest, ColumnQualifiedWithAnotherTableIsNotFound)
{
    Expr const expr = cmp(ComparisonOp::EQ, col("orders", "age"), lit(30));

    EXPECT_EQ(evalError(expr, fixtures::employeesTable()), StatusCode::NotFound);
}

TEST(EvaluateTest, ColumnNamesAreCaseSensitive)
{
    EXPECT_EQ(evalError(cmp(ComparisonOp::EQ, col("AGE"), lit(30)), fixtures::employeesTable()), StatusCode::NotFound);
}

// ---------------------------------------------------------------------------
// Malformed trees: InvalidArgument (a planner bug, not a user type error)
// ---------------------------------------------------------------------------

TEST(EvaluateTest, BareOperandAsAPredicateIsInvalid)
{
    Table const users = fixtures::usersTable();

    // `WHERE active` must be planned as `active = true`.
    EXPECT_EQ(evalError(col("active"), users), StatusCode::InvalidArgument);
    EXPECT_EQ(evalError(lit(true), users), StatusCode::InvalidArgument);
    EXPECT_EQ(evalError(andExpr(col("active"), isTrue("active")), users), StatusCode::InvalidArgument);
    EXPECT_EQ(evalError(notExpr(lit(true)), users), StatusCode::InvalidArgument);
}

TEST(EvaluateTest, BareLiteralMessageDoesNotContainTheValue)
{
    // Same rule as for type errors: a literal is a value, never in a message.
    Result<Mask> const result = evaluate(lit("hunter2"), fixtures::usersTable());

    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().message().find("hunter2"), std::string::npos)
        << "message must not contain the literal, got: " << result.status().message();
}

TEST(EvaluateTest, PredicateAsAComparisonOperandIsInvalid)
{
    // (age > 30) = true: operands must be columns or literals.
    Expr const expr = cmp(ComparisonOp::EQ, age(ComparisonOp::GT, 30), lit(true));

    EXPECT_EQ(evalError(expr, fixtures::employeesTable()), StatusCode::InvalidArgument);
}

TEST(EvaluateTest, MissingChildIsInvalid)
{
    Table const employees = fixtures::employeesTable();

    // Built by hand: the builders never leave a child empty.
    EXPECT_EQ(evalError(Expr { Not { nullptr } }, employees), StatusCode::InvalidArgument);
    EXPECT_EQ(evalError(Expr { Logical { LogicalOp::And, nullptr, std::make_unique<Expr>(age(ComparisonOp::GT, 30)) } },
                  employees),
        StatusCode::InvalidArgument);
    EXPECT_EQ(evalError(Expr { hegadb::plaintext::Comparison {
                            ComparisonOp::EQ, std::make_unique<Expr>(col("age")), nullptr } },
                  employees),
        StatusCode::InvalidArgument);
}
