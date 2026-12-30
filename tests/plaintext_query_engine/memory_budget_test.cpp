// Plan step 12: size estimates, the shared memory budget and its reservations.
//
// Contract: docs/interface.md, "Size estimate" and "Memory budget".

#include <hegadb/plaintext_query_engine/MemoryBudget.h>
#include <hegadb/plaintext_query_engine/Schema.h>
#include <hegadb/plaintext_query_engine/Status.h>
#include <hegadb/plaintext_query_engine/Table.h>
#include <hegadb/plaintext_query_engine/Value.h>

#include <gtest/gtest.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using namespace hegadb::plaintext;

constexpr std::size_t kCell = sizeof(Value);

static_assert(!std::is_copy_constructible_v<MemoryBudget> && !std::is_move_constructible_v<MemoryBudget>,
    "reservations point at the budget, so it must stay where it is");
static_assert(!std::is_convertible_v<std::size_t, MemoryBudget>, "the constructor must be explicit");
static_assert(!std::is_copy_constructible_v<MemoryReservation> && !std::is_copy_assignable_v<MemoryReservation>,
    "a copy would give the same bytes back twice");
static_assert(std::is_nothrow_move_constructible_v<MemoryReservation> && std::is_nothrow_move_assignable_v<MemoryReservation>);
static_assert(std::is_nothrow_destructible_v<MemoryReservation>);

} // namespace

// ---------------------------------------------------------------------------
// Estimates
// ---------------------------------------------------------------------------

TEST(EstimatedBytesTest, ValueIsItsSizePlusItsText)
{
    EXPECT_EQ(estimatedBytes(Value { }), kCell) << "NULL takes a cell too";
    EXPECT_EQ(estimatedBytes(Value { std::int64_t { 7 } }), kCell);
    EXPECT_EQ(estimatedBytes(Value { 1.5 }), kCell);
    EXPECT_EQ(estimatedBytes(Value { true }), kCell);
    EXPECT_EQ(estimatedBytes(Value { std::string { } }), kCell);
    EXPECT_EQ(estimatedBytes(Value { std::string(1000, 'x') }), kCell + 1000);
}

TEST(EstimatedBytesTest, RowAndTableAreTheirCells)
{
    Row const row { Value { std::int64_t { 1 } }, Value { std::string("four") }, Value { } };
    EXPECT_EQ(estimatedBytes(row), 3 * kCell + 4);

    Schema schema;
    ASSERT_TRUE(schema.addColumn({ "id", DataType::Integer, false }).ok());
    ASSERT_TRUE(schema.addColumn({ "name", DataType::String, true }).ok());
    ASSERT_TRUE(schema.addColumn({ "x", DataType::Float, true }).ok());
    Table table("t", schema);
    EXPECT_EQ(estimatedBytes(table), 0U) << "names aren't counted";
    ASSERT_TRUE(table.appendRow(row).ok());
    ASSERT_TRUE(table.appendRow(row).ok());
    EXPECT_EQ(estimatedBytes(table), 2 * estimatedBytes(row));
}

// ---------------------------------------------------------------------------
// One thread
// ---------------------------------------------------------------------------

TEST(MemoryBudgetTest, CountsWhatReservationsHold)
{
    MemoryBudget budget(100);
    EXPECT_EQ(budget.capacity(), 100U);
    EXPECT_EQ(budget.bytesInUse(), 0U);

    MemoryReservation a(&budget);
    EXPECT_EQ(budget.bytesInUse(), 0U) << "a new reservation is empty";
    ASSERT_TRUE(a.grow(30).ok());
    ASSERT_TRUE(a.grow(20).ok());
    EXPECT_EQ(a.bytes(), 50U);
    {
        MemoryReservation b(&budget);
        ASSERT_TRUE(b.grow(40).ok());
        EXPECT_EQ(budget.bytesInUse(), 90U);
    }
    EXPECT_EQ(budget.bytesInUse(), 50U) << "the destructor gives the bytes back";
}

TEST(MemoryBudgetTest, ExactlyFullIsAllowedOneMoreIsNot)
{
    MemoryBudget budget(100);
    MemoryReservation a(&budget);
    ASSERT_TRUE(a.grow(100).ok());

    MemoryReservation b(&budget);
    EXPECT_EQ(b.grow(1).code(), StatusCode::ResourceExhausted);
    EXPECT_TRUE(b.grow(0).ok());
    EXPECT_EQ(b.bytes(), 0U);
    EXPECT_EQ(budget.bytesInUse(), 100U);
}

TEST(MemoryBudgetTest, RefusedGrowChangesNothing)
{
    MemoryBudget budget(100);
    MemoryReservation a(&budget);
    ASSERT_TRUE(a.grow(60).ok());
    EXPECT_EQ(a.grow(41).code(), StatusCode::ResourceExhausted);
    EXPECT_EQ(a.bytes(), 60U) << "all or nothing";
    EXPECT_EQ(budget.bytesInUse(), 60U);
    EXPECT_TRUE(a.grow(40).ok()) << "a smaller piece still fits";
}

TEST(MemoryBudgetTest, HugeRequestDoesntWrapAround)
{
    MemoryBudget budget(100);
    MemoryReservation a(&budget);
    ASSERT_TRUE(a.grow(60).ok());
    // 60 + max is 59 in std::size_t, which would look like it fits.
    EXPECT_EQ(a.grow(std::numeric_limits<std::size_t>::max()).code(), StatusCode::ResourceExhausted);
    EXPECT_EQ(budget.bytesInUse(), 60U);
}

TEST(MemoryBudgetTest, ReleaseGivesBackOnceAndCanGrowAgain)
{
    MemoryBudget budget(100);
    MemoryReservation other(&budget);
    ASSERT_TRUE(other.grow(10).ok());
    {
        MemoryReservation a(&budget);
        ASSERT_TRUE(a.grow(50).ok());
        a.release();
        a.release();
        EXPECT_EQ(a.bytes(), 0U);
        EXPECT_EQ(budget.bytesInUse(), 10U);
        ASSERT_TRUE(a.grow(20).ok());
        EXPECT_EQ(budget.bytesInUse(), 30U);
    }
    EXPECT_EQ(budget.bytesInUse(), 10U);
}

TEST(MemoryBudgetTest, MovingTakesTheBytesAlong)
{
    MemoryBudget budget(100);
    {
        MemoryReservation a(&budget);
        ASSERT_TRUE(a.grow(50).ok());
        MemoryReservation const b(std::move(a));
        EXPECT_EQ(b.bytes(), 50U);
        EXPECT_EQ(a.bytes(), 0U); // NOLINT(bugprone-use-after-move): the contract says 0
        EXPECT_EQ(budget.bytesInUse(), 50U);
    }
    EXPECT_EQ(budget.bytesInUse(), 0U) << "given back once, not twice";
}

TEST(MemoryBudgetTest, AssigningGivesBackTheOldBytesFirst)
{
    MemoryBudget first(100);
    MemoryBudget second(100);
    MemoryReservation a(&first);
    ASSERT_TRUE(a.grow(30).ok());
    MemoryReservation b(&second);
    ASSERT_TRUE(b.grow(40).ok());

    a = std::move(b);
    EXPECT_EQ(first.bytesInUse(), 0U);
    EXPECT_EQ(second.bytesInUse(), 40U);
    EXPECT_EQ(a.bytes(), 40U);

    MemoryReservation& same = a;
    a = std::move(same);
    EXPECT_EQ(a.bytes(), 40U) << "assigning to itself changes nothing";

    a = MemoryReservation { };
    EXPECT_EQ(second.bytesInUse(), 0U);
}

TEST(MemoryBudgetTest, WithoutABudgetEverythingIsAllowed)
{
    MemoryReservation none;
    EXPECT_TRUE(none.grow(std::numeric_limits<std::size_t>::max()).ok());
    EXPECT_TRUE(none.grow(1).ok());
    EXPECT_EQ(none.bytes(), 0U);

    MemoryReservation null(nullptr);
    EXPECT_TRUE(null.grow(10).ok());
    EXPECT_EQ(null.bytes(), 0U);
}

TEST(MemoryBudgetTest, ExceptionGivesTheBytesBack)
{
    MemoryBudget budget(100);
    try {
        MemoryReservation a(&budget);
        ASSERT_TRUE(a.grow(50).ok());
        throw std::runtime_error("boom");
    } catch (std::runtime_error const&) {
    }
    EXPECT_EQ(budget.bytesInUse(), 0U);
}

// ---------------------------------------------------------------------------
// Several threads
// ---------------------------------------------------------------------------

// Eight threads want 8 x 30 = 240 of 100 bytes, over and over. If checking and
// adding were two separate steps, two threads would sooner or later both see
// the same free space.
TEST(MemoryBudgetTest, ManyThreadsNeverExceedTheCapacity)
{
    MemoryBudget budget(100);
    std::atomic<bool> exceeded { false };
    std::atomic<std::size_t> granted { 0 };
    std::atomic<std::size_t> refused { 0 };
    {
        std::vector<std::jthread> threads;
        for (int t = 0; t < 8; ++t) {
            threads.emplace_back([&] {
                for (int i = 0; i < 50'000; ++i) {
                    MemoryReservation reservation(&budget);
                    ++(reservation.grow(30).ok() ? granted : refused);
                    if (budget.bytesInUse() > budget.capacity()) {
                        exceeded = true;
                    }
                }
            });
        }
    }
    EXPECT_FALSE(exceeded);
    EXPECT_GT(granted, 0U);
    EXPECT_EQ(granted + refused, 400'000U);
    EXPECT_EQ(budget.bytesInUse(), 0U) << "no update got lost";
}
