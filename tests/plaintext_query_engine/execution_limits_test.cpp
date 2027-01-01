// Plan step 12: the operators and the facade under a deadline and a budget.
//
// Contract: docs/interface.md, "Execution context".

#include <hegadb/plaintext_query_engine/Batch.h>
#include <hegadb/plaintext_query_engine/Deadline.h>
#include <hegadb/plaintext_query_engine/Engine.h>
#include <hegadb/plaintext_query_engine/ExecutionContext.h>
#include <hegadb/plaintext_query_engine/Expr.h>
#include <hegadb/plaintext_query_engine/FilterOperator.h>
#include <hegadb/plaintext_query_engine/HashJoinOperator.h>
#include <hegadb/plaintext_query_engine/Mask.h>
#include <hegadb/plaintext_query_engine/MemoryBudget.h>
#include <hegadb/plaintext_query_engine/Plan.h>
#include <hegadb/plaintext_query_engine/PlanBuilder.h>
#include <hegadb/plaintext_query_engine/ProjectionOperator.h>
#include <hegadb/plaintext_query_engine/ScanOperator.h>
#include <hegadb/plaintext_query_engine/Table.h>

#include "operator_helpers.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using namespace hegadb::plaintext;
using namespace std::chrono_literals;
using hegadb::plaintext::test_support::FakeOperator;

using Clock = Deadline::Clock;

ExecutionContext expired()
{
    return ExecutionContext { Deadline(Clock::now() - 1ms), nullptr };
}

ExecutionContext within(MemoryBudget& budget)
{
    return ExecutionContext { Deadline(), &budget };
}

// rows rows with the columns k (always 1, so everything joins) and n.
Table sameKey(std::string const& name, std::size_t rows)
{
    Schema schema;
    EXPECT_TRUE(schema.addColumn({ "k", DataType::Integer, false }).ok());
    EXPECT_TRUE(schema.addColumn({ "n", DataType::Integer, false }).ok());
    Table table(name, schema);
    for (std::size_t n = 0; n < rows; ++n) {
        EXPECT_TRUE(table.appendRow({ Value { std::int64_t { 1 } }, Value { static_cast<std::int64_t>(n) } }).ok());
    }
    return table;
}

std::unique_ptr<FakeOperator> fake(std::size_t rows = 1)
{
    Table table = sameKey("t", rows);
    Schema const schema = table.schema();
    std::vector<std::size_t> sourceRows;
    for (std::size_t r = 0; r < rows; ++r) {
        sourceRows.push_back(r);
    }
    std::vector<Batch> batches;
    batches.push_back(Batch { std::move(table), std::move(sourceRows) });
    return std::make_unique<FakeOperator>(schema, std::move(batches));
}

StatusCode codeOfNext(Operator& op)
{
    return op.next().status().code();
}

Plan joinPlan(std::size_t left, std::size_t right, std::size_t batchSize = kDefaultBatchSize)
{
    Plan plan;
    plan.tables.emplace("l", sameKey("l", left));
    plan.tables.emplace("r", sameKey("r", right));
    plan.join = JoinSpec { "l", "k", "r", "k" };
    plan.batchSize = batchSize;
    return plan;
}

std::size_t const kPairBytes = 2 * sizeof(Value); // one row of sameKey

} // namespace

// ---------------------------------------------------------------------------
// Every operator's next() checks the deadline
// ---------------------------------------------------------------------------

TEST(OperatorDeadlineTest, Scan)
{
    Table const table = sameKey("t", 3);
    ScanOperator scan(table, 2, expired());
    ASSERT_TRUE(scan.open().ok());
    EXPECT_EQ(codeOfNext(scan), StatusCode::DeadlineExceeded);
    scan.close();
}

TEST(OperatorDeadlineTest, ScanOfAnEmptyTableChecksToo)
{
    Table const table = sameKey("t", 0);
    ScanOperator scan(table, 2, expired());
    ASSERT_TRUE(scan.open().ok());
    EXPECT_EQ(codeOfNext(scan), StatusCode::DeadlineExceeded);
    scan.close();
}

// The fakes know no deadline, so only the operator itself can notice it.
TEST(OperatorDeadlineTest, FilterBeforeAskingItsChild)
{
    auto maskChild = fake();
    FakeOperator const* const spy = maskChild.get();
    FilterOperator byMask(std::move(maskChild), Mask { 1 }, expired());
    ASSERT_TRUE(byMask.open().ok());
    EXPECT_EQ(codeOfNext(byMask), StatusCode::DeadlineExceeded);
    EXPECT_EQ(spy->nexts, 0);

    FilterOperator byPredicate(fake(), cmp(ComparisonOp::EQ, col("n"), lit(Value { std::int64_t { 0 } })), expired());
    ASSERT_TRUE(byPredicate.open().ok());
    EXPECT_EQ(codeOfNext(byPredicate), StatusCode::DeadlineExceeded);
}

TEST(OperatorDeadlineTest, ProjectionBeforeAskingItsChild)
{
    auto child = fake();
    FakeOperator const* const spy = child.get();
    ProjectionOperator projection(std::move(child), { "n" }, expired());
    ASSERT_TRUE(projection.open().ok());
    EXPECT_EQ(codeOfNext(projection), StatusCode::DeadlineExceeded);
    EXPECT_EQ(spy->nexts, 0);
}

TEST(OperatorDeadlineTest, JoinBeforeAskingItsProbeSide)
{
    auto probe = fake();
    FakeOperator const* const spy = probe.get();
    HashJoinOperator join({ fake(), "l", "k" }, { std::move(probe), "r", "k" }, expired());
    ASSERT_TRUE(join.open().ok()) << "only next() checks; the fakes know no deadline";
    EXPECT_EQ(codeOfNext(join), StatusCode::DeadlineExceeded);
    EXPECT_EQ(spy->nexts, 0);
}

TEST(OperatorDeadlineTest, NextBeforeOpenIsStillInvalidArgument)
{
    Table const table = sameKey("t", 1);
    ScanOperator scan(table, 1, expired());
    EXPECT_EQ(codeOfNext(scan), StatusCode::InvalidArgument);
    FilterOperator filter(fake(), Mask { 1 }, expired());
    EXPECT_EQ(codeOfNext(filter), StatusCode::InvalidArgument);
    ProjectionOperator projection(fake(), { "n" }, expired());
    EXPECT_EQ(codeOfNext(projection), StatusCode::InvalidArgument);
    HashJoinOperator join({ fake(), "l", "k" }, { fake(), "r", "k" }, expired());
    EXPECT_EQ(codeOfNext(join), StatusCode::InvalidArgument);
}

// 1500 x 1500 equal keys: one next() call would build over two million rows. The
// deadline passes long before that, in the middle of the call.
TEST(OperatorDeadlineTest, JoinChecksInTheMiddleOfAHugeBatch)
{
    ExecutionContext const context { Deadline(Clock::now() + 50ms), nullptr };
    HashJoinOperator join({ fake(1500), "l", "k" }, { fake(1500), "r", "k" }, context);
    ASSERT_TRUE(join.open().ok());
    EXPECT_EQ(codeOfNext(join), StatusCode::DeadlineExceeded) << "checking only between batches is too late here";
    join.close();
}

// ---------------------------------------------------------------------------
// The facade
// ---------------------------------------------------------------------------

TEST(EngineDeadlineTest, EveryKindOfPlanStops)
{
    auto const sink = [](Table const&) { ADD_FAILURE() << "no batch may come out"; return Status(); };

    Plan const join = joinPlan(3, 3);
    EXPECT_EQ(execute(join, expired()).status().code(), StatusCode::DeadlineExceeded);
    EXPECT_EQ(executeStreaming(join, sink, expired()).code(), StatusCode::DeadlineExceeded);

    Plan single;
    single.tables.emplace("t", sameKey("t", 3));
    EXPECT_EQ(execute(single, expired()).status().code(), StatusCode::DeadlineExceeded);
    single.masks.emplace("t", Mask { 1, 0, 1 });
    EXPECT_EQ(executeStreaming(single, sink, expired()).code(), StatusCode::DeadlineExceeded);
}

TEST(EngineDeadlineTest, InvalidPlanIsReportedAsInvalid)
{
    Plan plan = joinPlan(1, 1);
    plan.projection = { "l.nope" };
    EXPECT_EQ(execute(plan, expired()).status().code(), StatusCode::NotFound);
}

TEST(EngineDeadlineTest, PassingBetweenBatchesStopsTheRest)
{
    Plan plan;
    plan.tables.emplace("t", sameKey("t", 100));
    plan.batchSize = 1;
    std::size_t batches = 0;
    Status const status = executeStreaming(
        plan,
        [&batches](Table const&) {
            ++batches;
            std::this_thread::sleep_for(20ms); // 2 s for all of them
            return Status();
        },
        ExecutionContext { Deadline(Clock::now() + 200ms), nullptr });
    EXPECT_EQ(status.code(), StatusCode::DeadlineExceeded);
    EXPECT_LE(batches, 11U) << "one more batch at most after the deadline";
}

TEST(EngineDeadlineTest, EnoughTimeChangesNothing)
{
    MemoryBudget budget(1'000'000);
    ExecutionContext const context { Deadline(Clock::now() + 1h), &budget };
    Plan const plan = joinPlan(5, 7, 2);
    Result<Table> const result = execute(plan, context);
    ASSERT_TRUE(result.ok()) << result.status().message();
    EXPECT_EQ(result.value().rowCount(), 35U);
    EXPECT_EQ(budget.bytesInUse(), 0U);
}

// ---------------------------------------------------------------------------
// The join and the memory budget
// ---------------------------------------------------------------------------

TEST(JoinMemoryTest, HoldsTheBuildSideAndTheCurrentBatch)
{
    MemoryBudget budget(1'000'000);
    Table const left = sameKey("l", 10);
    Table const right = sameKey("r", 4);
    HashJoinOperator join(
        { std::make_unique<ScanOperator>(left, 3), "l", "k" },
        { std::make_unique<ScanOperator>(right, 2), "r", "k" }, within(budget));
    EXPECT_EQ(budget.bytesInUse(), 0U);

    ASSERT_TRUE(join.open().ok());
    std::size_t const build = 10 * kPairBytes;
    EXPECT_EQ(budget.bytesInUse(), build);

    std::size_t const batch = 20 * 2 * kPairBytes; // 2 probe rows x 10 matches, two tables wide
    for (int i = 0; i < 2; ++i) {
        ASSERT_TRUE(join.next().value().has_value());
        EXPECT_EQ(budget.bytesInUse(), build + batch) << "the batch before must be given back";
    }
    ASSERT_FALSE(join.next().value().has_value());
    EXPECT_EQ(budget.bytesInUse(), build);

    join.close();
    EXPECT_EQ(budget.bytesInUse(), 0U);
}

TEST(JoinMemoryTest, OpeningAgainDoesntCountTwice)
{
    MemoryBudget budget(1'000'000);
    Table const left = sameKey("l", 10);
    Table const right = sameKey("r", 4);
    HashJoinOperator join(
        { std::make_unique<ScanOperator>(left, 3), "l", "k" },
        { std::make_unique<ScanOperator>(right, 2), "r", "k" }, within(budget));
    for (int i = 0; i < 3; ++i) {
        ASSERT_TRUE(join.open().ok());
        EXPECT_EQ(budget.bytesInUse(), 10 * kPairBytes);
        ASSERT_TRUE(join.next().ok());
        join.close(); // before the end
        EXPECT_EQ(budget.bytesInUse(), 0U);
    }
}

TEST(JoinMemoryTest, BuildSideOverTheBudget)
{
    Table const left = sameKey("l", 10);
    Table const right = sameKey("r", 1);
    MemoryBudget budget(10 * kPairBytes - 1);
    HashJoinOperator join(
        { std::make_unique<ScanOperator>(left, 3), "l", "k" },
        { std::make_unique<ScanOperator>(right, 1), "r", "k" }, within(budget));
    EXPECT_EQ(join.open().code(), StatusCode::ResourceExhausted);
    EXPECT_EQ(budget.bytesInUse(), 0U) << "a failed open() keeps nothing";
}

// Over two million output rows would need hundreds of megabytes. The budget stops the
// join at the first row that doesn't fit, not after the batch.
TEST(JoinMemoryTest, HugeOutputStopsAtTheBudget)
{
    MemoryBudget budget(5'000'000);
    Plan const plan = joinPlan(1500, 1500, 2000);
    std::size_t sinkCalls = 0;
    Status const status = executeStreaming(
        plan,
        [&sinkCalls](Table const&) { ++sinkCalls; return Status(); }, within(budget));
    EXPECT_EQ(status.code(), StatusCode::ResourceExhausted);
    EXPECT_EQ(sinkCalls, 0U);
    EXPECT_EQ(budget.bytesInUse(), 0U);
}

TEST(JoinMemoryTest, NothingLeftAfterTheDeadline)
{
    MemoryBudget budget(1'000'000'000);
    Plan const plan = joinPlan(1500, 1500, 2000);
    EXPECT_EQ(execute(plan, ExecutionContext { Deadline(Clock::now() + 50ms), &budget }).status().code(), StatusCode::DeadlineExceeded);
    EXPECT_EQ(budget.bytesInUse(), 0U);
}
