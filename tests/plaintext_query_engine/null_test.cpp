// Tests for NULL (step 8): a missing value. NULL is std::monostate inside
// Value; a column says whether it may hold NULL; comparisons with NULL are
// unknown, AND/OR/NOT follow SQL's three-valued logic, and only rows that are
// TRUE pass. NULL join keys never match.

#include "fixtures.h"
#include "operator_helpers.h"

#include <hegadb/plaintext_query_engine/Batch.h>
#include <hegadb/plaintext_query_engine/Column.h>
#include <hegadb/plaintext_query_engine/DataType.h>
#include <hegadb/plaintext_query_engine/Evaluate.h>
#include <hegadb/plaintext_query_engine/Execute.h>
#include <hegadb/plaintext_query_engine/Expr.h>
#include <hegadb/plaintext_query_engine/FilterOperator.h>
#include <hegadb/plaintext_query_engine/HashJoinOperator.h>
#include <hegadb/plaintext_query_engine/Mask.h>
#include <hegadb/plaintext_query_engine/Operator.h>
#include <hegadb/plaintext_query_engine/ProjectionOperator.h>
#include <hegadb/plaintext_query_engine/Result.h>
#include <hegadb/plaintext_query_engine/ScanOperator.h>
#include <hegadb/plaintext_query_engine/Schema.h>
#include <hegadb/plaintext_query_engine/Status.h>
#include <hegadb/plaintext_query_engine/Table.h>
#include <hegadb/plaintext_query_engine/Value.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

using hegadb::plaintext::andExpr;
using hegadb::plaintext::Batch;
using hegadb::plaintext::cmp;
using hegadb::plaintext::col;
using hegadb::plaintext::Column;
using hegadb::plaintext::ColumnDef;
using hegadb::plaintext::ComparisonOp;
using hegadb::plaintext::DataType;
using hegadb::plaintext::evaluate;
using hegadb::plaintext::execute;
using hegadb::plaintext::Expr;
using hegadb::plaintext::FilterOperator;
using hegadb::plaintext::HashJoinOperator;
using hegadb::plaintext::isNull;
using hegadb::plaintext::JoinInput;
using hegadb::plaintext::lit;
using hegadb::plaintext::Mask;
using hegadb::plaintext::notExpr;
using hegadb::plaintext::Operator;
using hegadb::plaintext::orExpr;
using hegadb::plaintext::ProjectionOperator;
using hegadb::plaintext::Result;
using hegadb::plaintext::Row;
using hegadb::plaintext::ScanOperator;
using hegadb::plaintext::Schema;
using hegadb::plaintext::Status;
using hegadb::plaintext::StatusCode;
using hegadb::plaintext::Table;
using hegadb::plaintext::typeOf;
using hegadb::plaintext::toString;
using hegadb::plaintext::Value;
using hegadb::plaintext::fixtures::appendRows;
using hegadb::plaintext::fixtures::kNull;
using hegadb::plaintext::fixtures::makeSchema;
using hegadb::plaintext::test_support::columnValues;
using hegadb::plaintext::test_support::drain;
using hegadb::plaintext::test_support::ints;
namespace fixtures = hegadb::plaintext::fixtures;

namespace {

static_assert(std::is_constructible_v<Value, std::monostate>, "Value holds std::monostate for NULL");
static_assert(std::is_constructible_v<Column, DataType, bool>, "Column(DataType type, bool nullable)");
static_assert(std::is_constructible_v<Column, DataType>, "Column(DataType type): nullable by default");

using Ids = std::vector<std::int64_t>;
using Names = std::vector<std::string>;

std::unique_ptr<Operator> scan(Table const& table, std::size_t batchSize)
{
    return std::make_unique<ScanOperator>(table, batchSize);
}

// The ids of the people rows whose mask byte is set.
Ids idsWhere(Expr const& predicate)
{
    Table const people = fixtures::peopleTable();
    Result<Mask> const mask = evaluate(predicate, people);
    if (!mask.ok()) {
        ADD_FAILURE() << "evaluate failed: " << mask.status().message();
        return {};
    }
    EXPECT_EQ(mask.value().size(), people.rowCount());
    Ids ids;
    for (std::size_t i = 0; i < mask.value().size() && i < people.rowCount(); ++i) {
        if (mask.value()[i] != 0) {
            ids.push_back(std::get<std::int64_t>(people.row(i)[0]));
        }
    }
    return ids;
}

Expr ageOver30()
{
    return cmp(ComparisonOp::GT, col("age"), lit(30));
}

Expr isActive()
{
    return cmp(ComparisonOp::EQ, col("active"), lit(true));
}

} // namespace

// ---------------------------------------------------------------------------
// Value
// ---------------------------------------------------------------------------

TEST(NullValueTest, MonostateIsNull)
{
    EXPECT_TRUE(isNull(Value { std::monostate {} }));
    EXPECT_TRUE(isNull(kNull));
}

TEST(NullValueTest, ADefaultValueIsNull)
{
    // std::monostate is the variant's first alternative, so a Value that was
    // never given anything is NULL, not a silent 0.
    EXPECT_TRUE(isNull(Value {}));
}

TEST(NullValueTest, ZeroEmptyAndFalseAreNotNull)
{
    EXPECT_FALSE(isNull(Value { std::int64_t { 0 } }));
    EXPECT_FALSE(isNull(Value { 0.0 }));
    EXPECT_FALSE(isNull(Value { std::string {} }));
    EXPECT_FALSE(isNull(Value { false }));
}

TEST(NullValueTest, ToStringPrintsNULL)
{
    EXPECT_EQ(toString(kNull), "NULL");
}

TEST(NullValueTest, NullEqualsNullAsAValue)
{
    // As C++ values two NULLs compare equal (std::variant's ==). That is
    // storage, not SQL: in a query, NULL = NULL is unknown (see below).
    EXPECT_EQ(kNull, Value {});
    EXPECT_NE(kNull, Value { std::int64_t { 0 } });
}

// ---------------------------------------------------------------------------
// Schema, Column, Table
// ---------------------------------------------------------------------------

TEST(NullSchemaTest, ColumnsAreNullableByDefault)
{
    // As in main's grammar: nullable unless NOT NULL is given.
    ColumnDef const column { "age", DataType::Integer };
    EXPECT_TRUE(column.nullable);
}

TEST(NullSchemaTest, SchemaKeepsTheNullableFlag)
{
    Schema schema;
    ASSERT_TRUE(schema.addColumn({ "id", DataType::Integer, false }).ok());
    ASSERT_TRUE(schema.addColumn({ "age", DataType::Integer, true }).ok());

    EXPECT_FALSE(schema.column(0).nullable);
    EXPECT_TRUE(schema.column(1).nullable);
}

TEST(NullSchemaTest, NullIsAValueTypeNotAColumnType)
{
    // typeOf(NULL) is DataType::Null, but no column can have that type:
    // a column holds Integers (say) that may be missing, never "only NULLs".
    EXPECT_EQ(typeOf(kNull), DataType::Null);

    Schema schema;
    Status const status = schema.addColumn({ "nothing", DataType::Null });
    EXPECT_EQ(status.code(), StatusCode::InvalidArgument);
    EXPECT_EQ(schema.size(), 0u) << "a failed add changes nothing";
}

TEST(NullColumnTest, NullableColumnAcceptsNull)
{
    Column column { DataType::Integer, true };

    EXPECT_TRUE(column.append(kNull).ok());
    EXPECT_TRUE(column.append(Value { std::int64_t { 7 } }).ok());

    ASSERT_EQ(column.size(), 2u);
    EXPECT_TRUE(isNull(column.at(0)));
    EXPECT_EQ(column.at(1), Value { std::int64_t { 7 } });
    EXPECT_TRUE(column.nullable());
}

TEST(NullColumnTest, ColumnIsNullableUnlessToldOtherwise)
{
    Column column { DataType::String };

    EXPECT_TRUE(column.nullable());
    EXPECT_TRUE(column.append(kNull).ok());
}

TEST(NullColumnTest, NonNullableColumnRejectsNull)
{
    Column column { DataType::Integer, false };

    EXPECT_EQ(column.append(kNull).code(), StatusCode::TypeMismatch);
    EXPECT_EQ(column.size(), 0u);
    EXPECT_FALSE(column.nullable());
    EXPECT_TRUE(column.append(Value { std::int64_t { 1 } }).ok());
}

TEST(NullColumnTest, NullFitsEveryTypeOfNullableColumn)
{
    for (DataType type : { DataType::Integer, DataType::Float, DataType::String, DataType::Boolean }) {
        Column column { type };
        EXPECT_TRUE(column.append(kNull).ok()) << toString(type);
    }
}

TEST(NullColumnTest, TypesAreStillCheckedInANullableColumn)
{
    Column column { DataType::Integer, true };

    EXPECT_EQ(column.append(Value { 1.5 }).code(), StatusCode::TypeMismatch);
}

TEST(NullTableTest, ColumnsTakeTheirNullableFlagFromTheSchema)
{
    Table const people = fixtures::peopleTable();

    EXPECT_FALSE(people.column("id").value()->nullable());
    EXPECT_TRUE(people.column("age").value()->nullable());
}

TEST(NullTableTest, PeopleLoads)
{
    Table const people = fixtures::peopleTable();

    EXPECT_EQ(people.rowCount(), fixtures::kPeopleRows);
    EXPECT_TRUE(isNull(people.row(1)[1]));  // ben's age
    EXPECT_TRUE(isNull(people.row(2)[3]));  // id 3's active
    EXPECT_FALSE(isNull(people.row(0)[1])); // ann's age
}

TEST(NullTableTest, AppendRowRejectsNullInANotNullColumnAndAddsNothing)
{
    Table people = fixtures::peopleTable();

    Status const status = people.appendRow({ kNull, 50, "eve", true });

    EXPECT_EQ(status.code(), StatusCode::TypeMismatch);
    EXPECT_NE(status.message().find("id"), std::string::npos) << "the message names the column: " << status.message();
    EXPECT_EQ(people.rowCount(), fixtures::kPeopleRows);
    for (std::string const& name : Names { "id", "age", "name", "active" }) {
        EXPECT_EQ(people.column(name).value()->size(), fixtures::kPeopleRows) << name;
    }
}

TEST(NullTableTest, AppendRowAcceptsNullInNullableColumns)
{
    Table people = fixtures::peopleTable();

    EXPECT_TRUE(people.appendRow({ 6, kNull, kNull, kNull }).ok());
    EXPECT_EQ(people.rowCount(), 6u);
}

// ---------------------------------------------------------------------------
// evaluate: comparisons with NULL are unknown, and unknown rows don't pass
// ---------------------------------------------------------------------------

TEST(NullEvaluateTest, ComparisonExcludesNullRows)
{
    EXPECT_EQ(idsWhere(ageOver30()), (Ids { 3, 4 }));
}

TEST(NullEvaluateTest, NotOfAComparisonStillExcludesNullRows)
{
    // NOT unknown is unknown, so rows 2 and 5 are in neither answer.
    EXPECT_EQ(idsWhere(notExpr(ageOver30())), (Ids { 1 }));
}

TEST(NullEvaluateTest, AConditionAndItsOppositeDontCoverNullRows)
{
    Expr const either = orExpr(ageOver30(), cmp(ComparisonOp::LTE, col("age"), lit(30)));
    EXPECT_EQ(idsWhere(either), (Ids { 1, 3, 4 }));
}

TEST(NullEvaluateTest, TrueOrUnknownPasses)
{
    // Row 5: active TRUE, age NULL. Row 3: active NULL, age 35.
    EXPECT_EQ(idsWhere(orExpr(isActive(), ageOver30())), (Ids { 1, 3, 4, 5 }));
}

TEST(NullEvaluateTest, FalseOrUnknownDoesNotPass)
{
    // Row 2: active FALSE, age NULL -> unknown, not TRUE.
    Ids const ids = idsWhere(orExpr(isActive(), ageOver30()));
    EXPECT_EQ(std::count(ids.begin(), ids.end(), 2), 0);
}

TEST(NullEvaluateTest, TrueAndUnknownDoesNotPass)
{
    // Row 5: TRUE AND unknown = unknown. Row 3: unknown AND TRUE = unknown.
    EXPECT_EQ(idsWhere(andExpr(isActive(), ageOver30())), (Ids { 4 }));
}

TEST(NullEvaluateTest, FalseAndUnknownIsFalseSoItsNotPasses)
{
    // Row 2: FALSE AND unknown = FALSE, so NOT (...) is TRUE.
    // Row 5: TRUE AND unknown = unknown, so NOT (...) is unknown.
    // A two-valued evaluator that treats unknown as FALSE gets 1, 2, 3, 5.
    EXPECT_EQ(idsWhere(notExpr(andExpr(isActive(), ageOver30()))), (Ids { 1, 2 }));
}

TEST(NullEvaluateTest, NotOfAnOrWithUnknown)
{
    // Row 2: FALSE OR unknown = unknown -> NOT unknown = unknown.
    EXPECT_EQ(idsWhere(notExpr(orExpr(isActive(), ageOver30()))), (Ids {}));
}

TEST(NullEvaluateTest, StringAndBooleanColumnsWithNulls)
{
    EXPECT_EQ(idsWhere(cmp(ComparisonOp::NEQ, col("name"), lit("ben"))), (Ids { 1, 4 }));
    EXPECT_EQ(idsWhere(notExpr(isActive())), (Ids { 2 }));
}

TEST(NullEvaluateTest, ColumnAgainstColumnIsUnknownWhenEitherIsNull)
{
    // age > id: rows 2 and 5 have no age.
    EXPECT_EQ(idsWhere(cmp(ComparisonOp::GT, col("age"), col("id"))), (Ids { 1, 3, 4 }));
}

TEST(NullEvaluateTest, LiteralOnTheLeftWithNulls)
{
    // 30 < age is age > 30 turned around: the same NULL rows drop out.
    EXPECT_EQ(idsWhere(cmp(ComparisonOp::LT, lit(30), col("age"))), (Ids { 3, 4 }));
}

TEST(NullEvaluateTest, EqualsNullLiteralMatchesNothing)
{
    // SQL's classic trap: "age = NULL" is unknown for every row, even the
    // rows whose age is NULL. (Finding NULLs needs IS NULL, a later step.)
    EXPECT_EQ(idsWhere(cmp(ComparisonOp::EQ, col("age"), lit(kNull))), (Ids {}));
    EXPECT_EQ(idsWhere(cmp(ComparisonOp::NEQ, col("age"), lit(kNull))), (Ids {}));
    EXPECT_EQ(idsWhere(notExpr(cmp(ComparisonOp::EQ, col("age"), lit(kNull)))), (Ids {}));
}

TEST(NullEvaluateTest, NullLiteralIsNotTypeChecked)
{
    // A NULL literal has no type, so it fits any column and any operator,
    // even < on a Boolean column. Every row is unknown.
    EXPECT_EQ(idsWhere(cmp(ComparisonOp::LT, col("active"), lit(kNull))), (Ids {}));
    EXPECT_EQ(idsWhere(cmp(ComparisonOp::GT, lit(kNull), col("name"))), (Ids {}));
}

TEST(NullEvaluateTest, NullLiteralAgainstALiteral)
{
    EXPECT_EQ(idsWhere(cmp(ComparisonOp::EQ, lit(kNull), lit(kNull))), (Ids {}));
    EXPECT_EQ(idsWhere(cmp(ComparisonOp::EQ, lit(1), lit(kNull))), (Ids {}));
    EXPECT_EQ(idsWhere(orExpr(cmp(ComparisonOp::EQ, lit(1), lit(kNull)), cmp(ComparisonOp::EQ, lit(1), lit(1)))),
        (Ids { 1, 2, 3, 4, 5 }));
}

TEST(NullEvaluateTest, ErrorsStillComeFirst)
{
    Table const people = fixtures::peopleTable();

    // An unknown column is still NotFound, even next to a NULL literal.
    EXPECT_EQ(evaluate(cmp(ComparisonOp::EQ, col("nope"), lit(kNull)), people).status().code(), StatusCode::NotFound);
    // Types are checked from the schema, NULLs or not.
    EXPECT_EQ(evaluate(cmp(ComparisonOp::GT, col("name"), lit(30)), people).status().code(), StatusCode::TypeMismatch);
    // A bare NULL literal is not a predicate.
    EXPECT_EQ(evaluate(lit(kNull), people).status().code(), StatusCode::InvalidArgument);
}

TEST(NullEvaluateTest, MaskBytesAreZeroOrOne)
{
    Table const people = fixtures::peopleTable();
    Result<Mask> const mask = evaluate(orExpr(isActive(), notExpr(ageOver30())), people);

    ASSERT_TRUE(mask.ok()) << mask.status().message();
    for (auto const byte : mask.value()) {
        EXPECT_TRUE(byte == 0 || byte == 1) << static_cast<int>(byte);
    }
}

// ---------------------------------------------------------------------------
// Operators
// ---------------------------------------------------------------------------

TEST(NullOperatorTest, FilterKeepsOnlyTrueRows)
{
    Table const people = fixtures::peopleTable();
    FilterOperator filter { scan(people, 2), notExpr(andExpr(isActive(), ageOver30())) };

    EXPECT_EQ(columnValues(drain(filter), "id"), ints({ 1, 2 }));
}

TEST(NullOperatorTest, NullsPassThroughScanAndProjection)
{
    Table const people = fixtures::peopleTable();
    ProjectionOperator projection { scan(people, 2), Names { "name", "id" } };

    Result<Table> const result = execute(projection);

    ASSERT_TRUE(result.ok()) << result.status().message();
    std::vector<Value> const names = columnValues(result.value(), "name");
    ASSERT_EQ(names.size(), 5u);
    EXPECT_TRUE(isNull(names[2]));
    EXPECT_TRUE(isNull(names[4]));
    EXPECT_EQ(names[1], Value { std::string { "ben" } });
}

TEST(NullOperatorTest, ProjectionKeepsTheNullableFlags)
{
    Table const people = fixtures::peopleTable();
    ProjectionOperator projection { scan(people, 2), Names { "age", "id" } };
    ASSERT_TRUE(projection.open().ok());

    EXPECT_TRUE(projection.outputSchema().column(0).nullable);
    EXPECT_FALSE(projection.outputSchema().column(1).nullable);
    projection.close();
}

// ---------------------------------------------------------------------------
// Hash join: NULL keys never match
// ---------------------------------------------------------------------------

namespace {

// left  (k, a): (1, a1) (NULL, a2) (2, a3) (NULL, a4)
// right (k, b): (NULL, b1) (1, b2) (NULL, b3) (2, b4)
// Matching on equal keys gives (a1, b2) and (a3, b4). If NULL matched NULL,
// the four NULL pairs (a2|a4 x b1|b3) would come out too.
Table leftWithNullKeys()
{
    Table table { "left", makeSchema({ { "k", DataType::Integer }, { "a", DataType::String } }) };
    appendRows(table, { { 1, "a1" }, { kNull, "a2" }, { 2, "a3" }, { kNull, "a4" } });
    return table;
}

Table rightWithNullKeys()
{
    Table table { "right", makeSchema({ { "k", DataType::Integer }, { "b", DataType::String } }) };
    appendRows(table, { { kNull, "b1" }, { 1, "b2" }, { kNull, "b3" }, { 2, "b4" } });
    return table;
}

std::vector<Value> strings(std::vector<std::string> const& texts)
{
    return { texts.begin(), texts.end() };
}

} // namespace

TEST(NullJoinTest, NullKeysProduceNoRows)
{
    Table const left = leftWithNullKeys();
    Table const right = rightWithNullKeys();
    HashJoinOperator join {
        JoinInput { scan(left, 2), "l", "k" },
        JoinInput { scan(right, 2), "r", "k" },
    };

    std::vector<Batch> const batches = drain(join);

    EXPECT_EQ(columnValues(batches, "l.a"), strings({ "a1", "a3" }));
    EXPECT_EQ(columnValues(batches, "r.b"), strings({ "b2", "b4" }));
}

TEST(NullJoinTest, NullKeysOnBothSidesOnlyGiveNoBatchAtAll)
{
    Table left { "left", makeSchema({ { "k", DataType::String } }) };
    appendRows(left, { { kNull }, { kNull } });
    Table right { "right", makeSchema({ { "k", DataType::String } }) };
    appendRows(right, { { kNull } });
    HashJoinOperator join {
        JoinInput { scan(left, 2), "l", "k" },
        JoinInput { scan(right, 2), "r", "k" },
    };

    EXPECT_TRUE(drain(join).empty());
}

TEST(NullJoinTest, NullsOutsideTheKeyAreKept)
{
    // Join people with itself on id (never NULL): every row matches itself,
    // and its NULL ages and names come through untouched.
    Table const people = fixtures::peopleTable();
    HashJoinOperator join {
        JoinInput { scan(people, 5), "p1", "id" },
        JoinInput { scan(people, 2), "p2", "id" },
    };

    Result<Table> const result = execute(join);

    ASSERT_TRUE(result.ok()) << result.status().message();
    EXPECT_EQ(result.value().rowCount(), 5u);
    std::vector<Value> const ages = columnValues(result.value(), "p2.age");
    ASSERT_EQ(ages.size(), 5u);
    EXPECT_TRUE(isNull(ages[1]));
    EXPECT_TRUE(isNull(ages[4]));
}

TEST(NullJoinTest, OutputKeepsEachColumnsNullableFlag)
{
    Table const people = fixtures::peopleTable();
    HashJoinOperator join {
        JoinInput { scan(people, 5), "p1", "id" },
        JoinInput { scan(people, 2), "p2", "id" },
    };
    ASSERT_TRUE(join.open().ok());

    Schema const& schema = join.outputSchema();
    EXPECT_FALSE(schema.column(0).nullable); // p1.id
    EXPECT_TRUE(schema.column(1).nullable);  // p1.age
    EXPECT_FALSE(schema.column(4).nullable); // p2.id
    join.close();
}

TEST(NullJoinTest, JoinOnANullableKeyAfterAFilter)
{
    // Build: people with age > 30 (ids 3, 4). Probe: people on age. Only
    // rows whose age equals 35 or 40 match; NULL ages never do.
    Table const people = fixtures::peopleTable();
    auto older = std::make_unique<FilterOperator>(scan(people, 5), ageOver30());
    HashJoinOperator join {
        JoinInput { std::move(older), "o", "age" },
        JoinInput { scan(people, 5), "p", "age" },
    };

    EXPECT_EQ(columnValues(drain(join), "p.id"), ints({ 3, 4 }));
}
