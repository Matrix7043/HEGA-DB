// Tests for cleanup across a whole plan (step 7): when something fails deep
// in a tree of operators, every child that was opened is closed again, and
// the same plan can run again afterwards.
//
// Two rules make that work, and each test here breaks one link of the chain:
//   - A failed open() leaves nothing open. A parent doesn't close a child
//     whose open() failed, so the child undoes its own partial work.
//   - After a failed next() the operator is still open. execute() closes the
//     root once, and each close() passes down to the children.

#include "fixtures.h"
#include "operator_helpers.h"

#include <hegadb/plaintext_query_engine/Batch.h>
#include <hegadb/plaintext_query_engine/Execute.h>
#include <hegadb/plaintext_query_engine/Expr.h>
#include <hegadb/plaintext_query_engine/FilterOperator.h>
#include <hegadb/plaintext_query_engine/HashJoinOperator.h>
#include <hegadb/plaintext_query_engine/Operator.h>
#include <hegadb/plaintext_query_engine/ProjectionOperator.h>
#include <hegadb/plaintext_query_engine/Result.h>
#include <hegadb/plaintext_query_engine/ScanOperator.h>
#include <hegadb/plaintext_query_engine/Status.h>
#include <hegadb/plaintext_query_engine/Table.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using hegadb::plaintext::Batch;
using hegadb::plaintext::cmp;
using hegadb::plaintext::col;
using hegadb::plaintext::ComparisonOp;
using hegadb::plaintext::execute;
using hegadb::plaintext::Expr;
using hegadb::plaintext::FilterOperator;
using hegadb::plaintext::HashJoinOperator;
using hegadb::plaintext::JoinInput;
using hegadb::plaintext::lit;
using hegadb::plaintext::Operator;
using hegadb::plaintext::ProjectionOperator;
using hegadb::plaintext::Result;
using hegadb::plaintext::ScanOperator;
using hegadb::plaintext::StatusCode;
using hegadb::plaintext::Table;
using hegadb::plaintext::test_support::FakeOperator;
namespace fixtures = hegadb::plaintext::fixtures;

namespace {

using Names = std::vector<std::string>;

std::unique_ptr<Operator> scan(Table const& table, std::size_t batchSize)
{
    return std::make_unique<ScanOperator>(table, batchSize);
}

// A predicate every order passes.
Expr anyAmount()
{
    return cmp(ComparisonOp::GT, col("amount"), lit(0.0));
}

// A batch of `table`'s rows at the given indexes, as Scan would make it.
Batch batchOf(Table const& table, std::vector<std::size_t> const& indexes)
{
    Table rows { table.name(), table.schema() };
    for (std::size_t i : indexes) {
        EXPECT_TRUE(rows.appendRow(table.row(i)).ok());
    }
    return Batch { std::move(rows), indexes };
}

} // namespace

TEST(PlanCleanupTest, ProjectionOpenErrorUnderAFilter)
{
    // filter -> projection {"nope"} -> fake. The projection opens the fake,
    // fails to resolve "nope", and must close the fake itself: the filter
    // never calls the projection's close(), and execute's filter.close() does
    // nothing because the filter never opened.
    Table const orders = fixtures::ordersTable();
    auto fake = std::make_unique<FakeOperator>(orders.schema(), std::vector<Batch> { batchOf(orders, { 0 }) });
    FakeOperator* spy = fake.get();
    FilterOperator filter { std::make_unique<ProjectionOperator>(std::move(fake), Names { "nope" }), anyAmount() };

    EXPECT_EQ(execute(filter).status().code(), StatusCode::NotFound);
    EXPECT_EQ(execute(filter).status().code(), StatusCode::NotFound); // the same error, not "opened twice"

    EXPECT_EQ(spy->opens, 2);
    EXPECT_EQ(spy->closes, 2);
}

TEST(PlanCleanupTest, FilterChildOpenErrorUnderAProjection)
{
    // projection -> filter -> fake. The fake's open() fails: nothing is open,
    // so once the fault is gone the plan runs normally.
    Table const orders = fixtures::ordersTable();
    auto fake = std::make_unique<FakeOperator>(orders.schema(), std::vector<Batch> { batchOf(orders, { 0 }) });
    fake->failOpen = true;
    FakeOperator* spy = fake.get();
    ProjectionOperator projection { std::make_unique<FilterOperator>(std::move(fake), anyAmount()), Names { "id" } };
    ASSERT_EQ(execute(projection).status().code(), StatusCode::Internal);

    spy->failOpen = false;
    Result<Table> const again = execute(projection);

    ASSERT_TRUE(again.ok()) << again.status().message();
    EXPECT_EQ(again.value().rowCount(), 1u);
}

TEST(PlanCleanupTest, JoinDrainErrorUnderAProjection)
{
    // projection {"*"} -> join. The build side fails while the join drains
    // it in open(): both of the join's children must be closed again.
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    auto build = std::make_unique<FakeOperator>(users.schema(), std::vector<Batch> { batchOf(users, { 0, 1 }) });
    build->failNextAt = 0;
    auto probe = std::make_unique<FakeOperator>(orders.schema(), std::vector<Batch> {});
    FakeOperator* buildSpy = build.get();
    FakeOperator* probeSpy = probe.get();
    auto join = std::make_unique<HashJoinOperator>(
        JoinInput { std::move(build), "users", "id" },
        JoinInput { std::move(probe), "orders", "user_id" });
    ProjectionOperator projection { std::move(join), Names { "*" } };

    EXPECT_EQ(execute(projection).status().code(), StatusCode::Internal);

    EXPECT_EQ(buildSpy->closes, buildSpy->opens);
    EXPECT_EQ(probeSpy->closes, probeSpy->opens);
}

TEST(PlanCleanupTest, NextErrorDeepInThePlanClosesEverything)
{
    // projection -> join -> (build: scan users, probe: filter -> fake).
    // The fake fails on its second next(), during the join's next(). Nothing
    // closes early: execute closes the projection, and that close reaches
    // the fake through the join and the filter. A second run fails at the
    // same point, not with "opened twice".
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    auto fake = std::make_unique<FakeOperator>(orders.schema(),
        std::vector<Batch> { batchOf(orders, { 0, 1 }), batchOf(orders, { 2 }) });
    fake->failNextAt = 1;
    FakeOperator* spy = fake.get();
    auto join = std::make_unique<HashJoinOperator>(
        JoinInput { scan(users, 4), "users", "id" },
        JoinInput { std::make_unique<FilterOperator>(std::move(fake), anyAmount()), "orders", "user_id" });
    ProjectionOperator projection { std::move(join), Names { "orders.id" } };

    EXPECT_EQ(execute(projection).status().code(), StatusCode::Internal);
    EXPECT_EQ(spy->opens, 1);
    EXPECT_EQ(spy->closes, 1);

    EXPECT_EQ(execute(projection).status().code(), StatusCode::Internal);
    EXPECT_EQ(spy->opens, 2);
    EXPECT_EQ(spy->closes, 2);
}
