// Tests for FilterOperator (step 6): keeps the rows that pass, either by
// evaluating a predicate on each batch (mode 1) or by looking each row up in
// a Mask supplied from outside, indexed by source row (mode 2).

#include "fixtures.h"
#include "operator_helpers.h"

#include <hegadb/plaintext_query_engine/Batch.h>
#include <hegadb/plaintext_query_engine/Evaluate.h>
#include <hegadb/plaintext_query_engine/Expr.h>
#include <hegadb/plaintext_query_engine/FilterOperator.h>
#include <hegadb/plaintext_query_engine/Mask.h>
#include <hegadb/plaintext_query_engine/Operator.h>
#include <hegadb/plaintext_query_engine/Result.h>
#include <hegadb/plaintext_query_engine/ScanOperator.h>
#include <hegadb/plaintext_query_engine/Status.h>
#include <hegadb/plaintext_query_engine/Table.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

using hegadb::plaintext::andExpr;
using hegadb::plaintext::Batch;
using hegadb::plaintext::cmp;
using hegadb::plaintext::col;
using hegadb::plaintext::ComparisonOp;
using hegadb::plaintext::evaluate;
using hegadb::plaintext::Expr;
using hegadb::plaintext::FilterOperator;
using hegadb::plaintext::lit;
using hegadb::plaintext::Mask;
using hegadb::plaintext::Operator;
using hegadb::plaintext::Result;
using hegadb::plaintext::ScanOperator;
using hegadb::plaintext::StatusCode;
using hegadb::plaintext::Table;
using hegadb::plaintext::test_support::batchSizes;
using hegadb::plaintext::test_support::columnValues;
using hegadb::plaintext::test_support::drain;
using hegadb::plaintext::test_support::FakeOperator;
using hegadb::plaintext::test_support::ints;
using hegadb::plaintext::test_support::sourceRowsOf;
namespace fixtures = hegadb::plaintext::fixtures;

namespace {

static_assert(std::is_constructible_v<FilterOperator, std::unique_ptr<Operator>, Expr>,
    "mode 1: FilterOperator(std::unique_ptr<Operator> child, Expr predicate)");
static_assert(std::is_constructible_v<FilterOperator, std::unique_ptr<Operator>, Mask>,
    "mode 2: FilterOperator(std::unique_ptr<Operator> child, Mask mask)");
static_assert(!std::is_copy_constructible_v<FilterOperator>, "a FilterOperator owns its child: not copyable");

using Rows = std::vector<std::size_t>;

std::unique_ptr<Operator> scan(Table const& table, std::size_t batchSize)
{
    return std::make_unique<ScanOperator>(table, batchSize);
}

Expr ageAtLeast(std::int64_t years)
{
    return cmp(ComparisonOp::GTE, col("age"), lit(years));
}

Expr reportRange()
{
    return andExpr(cmp(ComparisonOp::GTE, col("age"), lit(30)), cmp(ComparisonOp::LTE, col("age"), lit(40)));
}

// A batch of `table`'s rows at the given indexes, as Scan would make it.
Batch batchOf(Table const& table, Rows const& indexes)
{
    Table rows { table.name(), table.schema() };
    for (std::size_t i : indexes) {
        EXPECT_TRUE(rows.appendRow(table.row(i)).ok());
    }
    return Batch { std::move(rows), indexes };
}

} // namespace

// ---------------------------------------------------------------------------
// Mode 1: predicate
// ---------------------------------------------------------------------------

TEST(FilterTest, PredicateKeepsMatchingRows)
{
    // employees: age > 30 -> ids 1, 3, 5, 6, 7, 10 (fixtures.h known answer)
    Table const employees = fixtures::employeesTable();
    FilterOperator filter { scan(employees, 4), cmp(ComparisonOp::GT, col("age"), lit(30)) };

    std::vector<Batch> const batches = drain(filter);

    EXPECT_EQ(columnValues(batches, "id"), ints({ 1, 3, 5, 6, 7, 10 }));
    EXPECT_EQ(sourceRowsOf(batches), (Rows { 0, 2, 4, 5, 6, 9 }));
}

TEST(FilterTest, ReportTable42)
{
    Table const employees = fixtures::reportEmployeesTable();
    FilterOperator filter { scan(employees, 4), reportRange() };

    std::vector<Batch> const batches = drain(filter);

    EXPECT_EQ(columnValues(batches, "id"), ints({ 2, 3, 6, 10 }));
    EXPECT_EQ(columnValues(batches, "age"), ints({ 32, 30, 35, 38 }));
}

TEST(FilterTest, OutputKeepsEveryColumn)
{
    Table const employees = fixtures::employeesTable();
    FilterOperator filter { scan(employees, 4), cmp(ComparisonOp::EQ, col("id"), lit(8)) };

    std::vector<Batch> const batches = drain(filter);

    ASSERT_EQ(batches.size(), 1u);
    EXPECT_EQ(batches[0].rows.row(0), employees.row(7));
    EXPECT_EQ(batches[0].rows.name(), "employees");
}

TEST(FilterTest, QualifiedColumnsResolveAgainstTheBatch)
{
    Table const employees = fixtures::employeesTable();
    FilterOperator filter { scan(employees, 3), cmp(ComparisonOp::EQ, col("employees", "age"), lit(30)) };

    EXPECT_EQ(columnValues(drain(filter), "id"), ints({ 9 }));
}

TEST(FilterTest, EmptyBatchesAreSkippedNotReturned)
{
    // reportEmployees in batches of 2: only the last batch (ids 9, 10) has
    // age = 38. The four batches before it filter down to nothing.
    Table const employees = fixtures::reportEmployeesTable();
    FilterOperator filter { scan(employees, 2), cmp(ComparisonOp::EQ, col("age"), lit(38)) };

    std::vector<Batch> const batches = drain(filter);

    EXPECT_EQ(batchSizes(batches), (Rows { 1 }));
    EXPECT_EQ(sourceRowsOf(batches), (Rows { 9 }));
}

TEST(FilterTest, NoMatchingRowMeansTheFirstNextIsTheEnd)
{
    Table const employees = fixtures::employeesTable();
    FilterOperator filter { scan(employees, 3), ageAtLeast(1000) };
    ASSERT_TRUE(filter.open().ok());

    Result<std::optional<Batch>> const first = filter.next();

    ASSERT_TRUE(first.ok()) << first.status().message();
    EXPECT_FALSE(first.value().has_value());
    filter.close();
}

TEST(FilterTest, PredicateErrorIsReturnedByNext)
{
    Table const employees = fixtures::employeesTable();
    FilterOperator filter { scan(employees, 4), cmp(ComparisonOp::EQ, col("age"), lit("thirty")) };
    ASSERT_TRUE(filter.open().ok());

    Result<std::optional<Batch>> const result = filter.next();

    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::TypeMismatch);
    filter.close();
}

TEST(FilterTest, OutputSchemaIsTheChildSchema)
{
    Table const users = fixtures::usersTable();
    FilterOperator filter { scan(users, 2), cmp(ComparisonOp::EQ, col("active"), lit(true)) };
    ASSERT_TRUE(filter.open().ok());

    ASSERT_EQ(filter.outputSchema().size(), 3u);
    EXPECT_EQ(filter.outputSchema().column(2).name, "active");
    filter.close();
}

// ---------------------------------------------------------------------------
// Mode 2: external mask, indexed by source row
// ---------------------------------------------------------------------------

TEST(FilterTest, MaskKeepsTheRowsItSets)
{
    Table const employees = fixtures::reportEmployeesTable();
    //                                id: 1  2  3  4  5  6  7  8  9  10
    FilterOperator filter { scan(employees, 4), Mask { 0, 1, 1, 0, 0, 1, 0, 0, 0, 1 } };

    EXPECT_EQ(columnValues(drain(filter), "id"), ints({ 2, 3, 6, 10 }));
}

TEST(FilterTest, PredicateAndMaskFiltersReturnTheSameRows)
{
    // The mask a server would send for the predicate, computed here with
    // evaluate on the whole table. Both modes must agree, whatever the batch size.
    Table const employees = fixtures::employeesTable();
    Expr const predicate = andExpr(cmp(ComparisonOp::GT, col("age"), lit(25)),
        cmp(ComparisonOp::NEQ, col("dept"), lit("Sales")));
    Result<Mask> const mask = evaluate(predicate, employees);
    ASSERT_TRUE(mask.ok()) << mask.status().message();

    for (std::size_t batchSize : { std::size_t { 1 }, std::size_t { 3 }, std::size_t { 4 }, std::size_t { 10 } }) {
        FilterOperator byPredicate { scan(employees, batchSize),
            andExpr(cmp(ComparisonOp::GT, col("age"), lit(25)), cmp(ComparisonOp::NEQ, col("dept"), lit("Sales"))) };
        FilterOperator byMask { scan(employees, batchSize), mask.value() };

        std::vector<Batch> const a = drain(byPredicate);
        std::vector<Batch> const b = drain(byMask);

        EXPECT_EQ(sourceRowsOf(a), sourceRowsOf(b)) << "batch size " << batchSize;
        EXPECT_EQ(columnValues(a, "id"), columnValues(b, "id")) << "batch size " << batchSize;
        EXPECT_EQ(columnValues(a, "id"), ints({ 1, 2, 3, 5, 7, 8, 10 })) << "batch size " << batchSize;
    }
}

TEST(FilterTest, AnyNonZeroMaskByteCountsAsSet)
{
    // docs/interface.md, Masks: decrypted masks aren't guaranteed to be 0/1.
    Table const users = fixtures::usersTable();
    FilterOperator filter { scan(users, 4), Mask { 0, 2, 0, 255 } };

    EXPECT_EQ(columnValues(drain(filter), "id"), ints({ 2, 4 }));
}

TEST(FilterTest, MaskIsIndexedBySourceRowNotByPositionInTheBatch)
{
    // Batch 2 of users (batch size 2) holds rows 2 and 3. The mask sets only
    // row 3, so the filter must look at mask[sourceRow], not mask[i].
    Table const users = fixtures::usersTable();
    FilterOperator filter { scan(users, 2), Mask { 0, 0, 0, 1 } };

    std::vector<Batch> const batches = drain(filter);

    EXPECT_EQ(sourceRowsOf(batches), (Rows { 3 }));
    EXPECT_EQ(columnValues(batches, "name"), (std::vector<hegadb::plaintext::Value> { std::string { "dave" } }));
}

TEST(FilterTest, MaskShorterThanTheSourceIsInvalid)
{
    // 4 users, 3 flags: row 3 has no flag.
    Table const users = fixtures::usersTable();
    FilterOperator filter { scan(users, 4), Mask { 1, 1, 1 } };
    ASSERT_TRUE(filter.open().ok());

    Result<std::optional<Batch>> const result = filter.next();

    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    filter.close();
}

TEST(FilterTest, EverySourceRowIsCheckedAgainstTheMaskNotOnlyTheLast)
{
    // sourceRows aren't promised to be ascending. Row 5 is past the end of a
    // 3-flag mask even though the last source row (0) isn't.
    Table const employees = fixtures::employeesTable();
    std::vector<Batch> batches;
    batches.push_back(batchOf(employees, Rows { 5, 0 }));
    FilterOperator filter { std::make_unique<FakeOperator>(employees.schema(), std::move(batches)), Mask { 1, 1, 1 } };
    ASSERT_TRUE(filter.open().ok());

    Result<std::optional<Batch>> const result = filter.next();

    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    filter.close();
}

TEST(FilterTest, MaskOfAllZeroesReturnsNothing)
{
    Table const users = fixtures::usersTable();
    FilterOperator filter { scan(users, 2), Mask(4, 0) };

    EXPECT_TRUE(drain(filter).empty());
}

// ---------------------------------------------------------------------------
// Stacking: sourceRows survive a filter, so a mask works above a predicate
// ---------------------------------------------------------------------------

TEST(FilterTest, MaskFilterAbovePredicateFilter)
{
    // Report Table 4.2 again, in two steps: age >= 30 by predicate, then
    // age <= 40 by its mask (every row except ids 4 and 8).
    Table const employees = fixtures::reportEmployeesTable();
    auto lower = std::make_unique<FilterOperator>(scan(employees, 3), ageAtLeast(30));
    FilterOperator upper { std::move(lower), Mask { 1, 1, 1, 0, 1, 1, 1, 0, 1, 1 } };

    std::vector<Batch> const batches = drain(upper);

    EXPECT_EQ(columnValues(batches, "id"), ints({ 2, 3, 6, 10 }));
    EXPECT_EQ(sourceRowsOf(batches), (Rows { 1, 2, 5, 9 }));
}

// ---------------------------------------------------------------------------
// Lifecycle, with a fake child
// ---------------------------------------------------------------------------

TEST(FilterTest, OpenAndCloseReachTheChild)
{
    Table const users = fixtures::usersTable();
    auto fake = std::make_unique<FakeOperator>(users.schema(), std::vector<Batch> { batchOf(users, { 0, 1 }) });
    FakeOperator* spy = fake.get();
    FilterOperator filter { std::move(fake), cmp(ComparisonOp::EQ, col("active"), lit(true)) };

    std::vector<Batch> const batches = drain(filter);

    EXPECT_EQ(columnValues(batches, "id"), ints({ 1 }));
    EXPECT_EQ(spy->opens, 1);
    EXPECT_EQ(spy->closes, 1);
}

TEST(FilterTest, ChildOpenErrorIsReturned)
{
    Table const users = fixtures::usersTable();
    auto fake = std::make_unique<FakeOperator>(users.schema(), std::vector<Batch> {});
    fake->failOpen = true;
    FilterOperator filter { std::move(fake), cmp(ComparisonOp::EQ, col("active"), lit(true)) };

    EXPECT_EQ(filter.open().code(), StatusCode::Internal);
    filter.close();
}

TEST(FilterTest, ChildNextErrorIsReturned)
{
    Table const users = fixtures::usersTable();
    auto fake = std::make_unique<FakeOperator>(users.schema(), std::vector<Batch> { batchOf(users, { 0 }) });
    fake->failNextAt = 0;
    FilterOperator filter { std::move(fake), cmp(ComparisonOp::EQ, col("active"), lit(true)) };
    ASSERT_TRUE(filter.open().ok());

    EXPECT_EQ(filter.next().status().code(), StatusCode::Internal);
    filter.close();
}

TEST(FilterTest, EmptyInputBatchesAreSkippedToo)
{
    // A child may hand over a batch with zero rows; the filter never passes
    // one on.
    Table const users = fixtures::usersTable();
    auto fake = std::make_unique<FakeOperator>(users.schema(),
        std::vector<Batch> { batchOf(users, {}), batchOf(users, { 2, 3 }), batchOf(users, {}) });
    FilterOperator filter { std::move(fake), cmp(ComparisonOp::EQ, col("active"), lit(true)) };

    std::vector<Batch> const batches = drain(filter);

    EXPECT_EQ(batchSizes(batches), (Rows { 2 }));
}

TEST(FilterTest, MissingChildIsInvalid)
{
    FilterOperator filter { nullptr, cmp(ComparisonOp::EQ, col("active"), lit(true)) };

    EXPECT_EQ(filter.open().code(), StatusCode::InvalidArgument);
    filter.close();
}
