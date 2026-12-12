// Tests for execute (step 6): open the plan, drain it, close it, and put the
// batches together into one Table. Plans are built by hand here; the planner
// (step 8) will build them from SQL.

#include "fixtures.h"
#include "operator_helpers.h"

#include <hegadb/plaintext_query_engine/Batch.h>
#include <hegadb/plaintext_query_engine/DataType.h>
#include <hegadb/plaintext_query_engine/Execute.h>
#include <hegadb/plaintext_query_engine/Expr.h>
#include <hegadb/plaintext_query_engine/FilterOperator.h>
#include <hegadb/plaintext_query_engine/Operator.h>
#include <hegadb/plaintext_query_engine/ProjectionOperator.h>
#include <hegadb/plaintext_query_engine/Result.h>
#include <hegadb/plaintext_query_engine/ScanOperator.h>
#include <hegadb/plaintext_query_engine/Status.h>
#include <hegadb/plaintext_query_engine/Table.h>
#include <hegadb/plaintext_query_engine/Value.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

using hegadb::plaintext::andExpr;
using hegadb::plaintext::Batch;
using hegadb::plaintext::cmp;
using hegadb::plaintext::col;
using hegadb::plaintext::ComparisonOp;
using hegadb::plaintext::DataType;
using hegadb::plaintext::execute;
using hegadb::plaintext::FilterOperator;
using hegadb::plaintext::lit;
using hegadb::plaintext::Operator;
using hegadb::plaintext::ProjectionOperator;
using hegadb::plaintext::Result;
using hegadb::plaintext::ScanOperator;
using hegadb::plaintext::StatusCode;
using hegadb::plaintext::Table;
using hegadb::plaintext::Value;
using hegadb::plaintext::test_support::columnValues;
using hegadb::plaintext::test_support::FakeOperator;
using hegadb::plaintext::test_support::ints;
namespace fixtures = hegadb::plaintext::fixtures;

namespace {

static_assert(std::is_same_v<decltype(execute(std::declval<Operator&>())), Result<Table>>,
    "execute must take an Operator& and return Result<Table>");

using Names = std::vector<std::string>;

// The table, or an empty one plus a test failure when execute failed.
Table executeOk(Operator& root)
{
    Result<Table> result = execute(root);
    EXPECT_TRUE(result.ok()) << "execute failed: " << result.status().message();
    if (!result.ok()) {
        return Table { "failed", {} };
    }
    return std::move(result.value());
}

// SELECT id, age FROM employees WHERE age >= 30 AND age <= 40
// (report Table 4.2), as the planner will build it in step 8.
std::unique_ptr<Operator> reportPlan(Table const& employees, std::size_t batchSize)
{
    auto scan = std::make_unique<ScanOperator>(employees, batchSize);
    auto filter = std::make_unique<FilterOperator>(std::move(scan),
        andExpr(cmp(ComparisonOp::GTE, col("age"), lit(30)), cmp(ComparisonOp::LTE, col("age"), lit(40))));
    return std::make_unique<ProjectionOperator>(std::move(filter), Names { "id", "age" });
}

} // namespace

// ---------------------------------------------------------------------------
// End to end: SELECT ... FROM ... WHERE ..., in-process
// ---------------------------------------------------------------------------

TEST(ExecuteTest, ReportTable42EndToEnd)
{
    Table const employees = fixtures::reportEmployeesTable();
    std::unique_ptr<Operator> plan = reportPlan(employees, 4);

    Table const result = executeOk(*plan);

    ASSERT_EQ(result.schema().size(), 2u);
    EXPECT_EQ(result.schema().column(0).name, "id");
    EXPECT_EQ(result.schema().column(1).name, "age");
    EXPECT_EQ(result.rowCount(), 4u);
    EXPECT_EQ(columnValues(result, "id"), ints({ 2, 3, 6, 10 }));
    EXPECT_EQ(columnValues(result, "age"), ints({ 32, 30, 35, 38 }));
}

TEST(ExecuteTest, SelectWithWhereOnEmployees)
{
    // SELECT salary, dept FROM employees WHERE dept = 'Engineering' AND salary > 90000
    Table const employees = fixtures::employeesTable();
    auto filter = std::make_unique<FilterOperator>(std::make_unique<ScanOperator>(employees, 3),
        andExpr(cmp(ComparisonOp::EQ, col("dept"), lit("Engineering")), cmp(ComparisonOp::GT, col("salary"), lit(90000))));
    ProjectionOperator root { std::move(filter), Names { "salary", "dept" } };

    Table const result = executeOk(root);

    EXPECT_EQ(columnValues(result, "salary"), (std::vector<Value> { 120000.0, 95000.0, 99000.0 }));
    EXPECT_EQ(result.schema().column(1).type, DataType::String);
}

TEST(ExecuteTest, ResultDoesNotDependOnBatchSize)
{
    Table const employees = fixtures::reportEmployeesTable();

    for (std::size_t batchSize : { std::size_t { 1 }, std::size_t { 2 }, std::size_t { 3 }, std::size_t { 10 }, std::size_t { 64 } }) {
        std::unique_ptr<Operator> plan = reportPlan(employees, batchSize);
        Table const result = executeOk(*plan);
        EXPECT_EQ(columnValues(result, "id"), ints({ 2, 3, 6, 10 })) << "batch size " << batchSize;
    }
}

TEST(ExecuteTest, ScanAloneCopiesTheTable)
{
    Table const users = fixtures::usersTable();
    ScanOperator scan { users, 3 };

    Table const result = executeOk(scan);

    ASSERT_EQ(result.rowCount(), users.rowCount());
    for (std::size_t i = 0; i < users.rowCount(); ++i) {
        EXPECT_EQ(result.row(i), users.row(i)) << "row " << i;
    }
}

TEST(ExecuteTest, ResultTableIsNamedResult)
{
    Table const users = fixtures::usersTable();
    ScanOperator scan { users, 3 };

    EXPECT_EQ(executeOk(scan).name(), "result");
}

TEST(ExecuteTest, EmptyTableGivesAnEmptyResultWithTheSchema)
{
    Table const empty { "empty", fixtures::makeSchema({ { "id", DataType::Integer }, { "name", DataType::String } }) };
    ProjectionOperator root { std::make_unique<ScanOperator>(empty, 4), Names { "name" } };

    Table const result = executeOk(root);

    EXPECT_EQ(result.rowCount(), 0u);
    ASSERT_EQ(result.schema().size(), 1u);
    EXPECT_EQ(result.schema().column(0).name, "name");
}

TEST(ExecuteTest, NoMatchingRowGivesAnEmptyResultWithTheSchema)
{
    Table const employees = fixtures::employeesTable();
    FilterOperator root { std::make_unique<ScanOperator>(employees, 4), cmp(ComparisonOp::GT, col("age"), lit(1000)) };

    Table const result = executeOk(root);

    EXPECT_EQ(result.rowCount(), 0u);
    EXPECT_EQ(result.schema().size(), 4u);
}

TEST(ExecuteTest, SamePlanCanRunTwice)
{
    // execute closes the plan; open() after close() starts over.
    Table const employees = fixtures::reportEmployeesTable();
    std::unique_ptr<Operator> plan = reportPlan(employees, 4);

    Table const first = executeOk(*plan);
    Table const second = executeOk(*plan);

    EXPECT_EQ(columnValues(second, "id"), columnValues(first, "id"));
}

// ---------------------------------------------------------------------------
// Errors
// ---------------------------------------------------------------------------

TEST(ExecuteTest, UnknownProjectedColumnFails)
{
    Table const employees = fixtures::employeesTable();
    ProjectionOperator root { std::make_unique<ScanOperator>(employees, 4), Names { "height" } };

    Result<Table> const result = execute(root);

    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::NotFound);
}

TEST(ExecuteTest, PredicateTypeErrorFails)
{
    Table const employees = fixtures::employeesTable();
    FilterOperator root { std::make_unique<ScanOperator>(employees, 4), cmp(ComparisonOp::LT, col("dept"), lit(5)) };

    Result<Table> const result = execute(root);

    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::TypeMismatch);
}

// ---------------------------------------------------------------------------
// execute always closes the plan, exactly once
// ---------------------------------------------------------------------------

TEST(ExecuteTest, ClosesOnceAfterSuccess)
{
    Table const users = fixtures::usersTable();
    FakeOperator fake { users.schema(), {} };

    Result<Table> const result = execute(fake);

    EXPECT_TRUE(result.ok());
    EXPECT_EQ(fake.opens, 1);
    EXPECT_EQ(fake.closes, 1);
}

TEST(ExecuteTest, OpenErrorIsReturnedAndThePlanIsStillClosed)
{
    // A failed open may have opened some children already (a projection
    // opens its child, then finds an unknown column), so close() still runs.
    Table const users = fixtures::usersTable();
    FakeOperator fake { users.schema(), {} };
    fake.failOpen = true;

    Result<Table> const result = execute(fake);

    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::Internal);
    EXPECT_EQ(fake.nexts, 0);
    EXPECT_EQ(fake.closes, 1);
}

TEST(ExecuteTest, NextErrorIsReturnedAndThePlanIsStillClosed)
{
    Table const users = fixtures::usersTable();
    Table rows { users.name(), users.schema() };
    ASSERT_TRUE(rows.appendRow(users.row(0)).ok());
    FakeOperator fake { users.schema(), { Batch { rows, { 0 } }, Batch { rows, { 0 } } } };
    fake.failNextAt = 1; // the first batch arrives, the second call fails

    Result<Table> const result = execute(fake);

    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::Internal);
    EXPECT_EQ(fake.closes, 1);
}
