// Plan step 12: ConcurrencyGate.
//
// Contract: docs/interface.md, "Concurrency gate".

#include <hegadb/plaintext_query_engine/ConcurrencyGate.h>
#include <hegadb/plaintext_query_engine/Result.h>
#include <hegadb/plaintext_query_engine/Status.h>

#include <gtest/gtest.h>

#include <atomic>
#include <cstddef>
#include <optional>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using namespace hegadb::plaintext;
using Pass = ConcurrencyGate::Pass;

static_assert(!std::is_copy_constructible_v<ConcurrencyGate> && !std::is_move_constructible_v<ConcurrencyGate>);
static_assert(!std::is_copy_constructible_v<Pass> && !std::is_copy_assignable_v<Pass>, "a copy would leave twice");
static_assert(std::is_nothrow_move_constructible_v<Pass> && std::is_nothrow_move_assignable_v<Pass>);
static_assert(!std::is_default_constructible_v<Pass>, "only the gate hands out passes");

} // namespace

TEST(ConcurrencyGateTest, FullGateRefuses)
{
    ConcurrencyGate gate(2);
    EXPECT_EQ(gate.active(), 0U);
    Result<Pass> const a = gate.enter();
    Result<Pass> const b = gate.enter();
    ASSERT_TRUE(a.ok());
    ASSERT_TRUE(b.ok()) << "exactly the maximum is allowed";
    EXPECT_EQ(gate.active(), 2U);

    Result<Pass> const c = gate.enter();
    ASSERT_FALSE(c.ok());
    EXPECT_EQ(c.status().code(), StatusCode::ResourceExhausted);
    EXPECT_EQ(gate.active(), 2U) << "a refused query isn't counted";
}

TEST(ConcurrencyGateTest, PassLeavesWhenItDies)
{
    ConcurrencyGate gate(1);
    {
        Result<Pass> const pass = gate.enter();
        ASSERT_TRUE(pass.ok());
        EXPECT_FALSE(gate.enter().ok());
    }
    EXPECT_EQ(gate.active(), 0U);
    EXPECT_TRUE(gate.enter().ok());
}

TEST(ConcurrencyGateTest, MovedPassLeavesOnce)
{
    ConcurrencyGate gate(3);
    Result<Pass> const other = gate.enter();
    {
        Result<Pass> entered = gate.enter();
        ASSERT_TRUE(entered.ok());
        Pass const pass(std::move(entered.value()));
        EXPECT_EQ(gate.active(), 2U);
    }
    EXPECT_EQ(gate.active(), 1U) << "the moved-from pass must not leave as well";
}

TEST(ConcurrencyGateTest, AssigningLeavesTheOldGate)
{
    ConcurrencyGate first(1);
    ConcurrencyGate second(1);
    std::optional<Result<Pass>> a(first.enter());
    Result<Pass> b = second.enter();
    ASSERT_TRUE(a->ok() && b.ok());

    a->value() = std::move(b.value());
    EXPECT_EQ(first.active(), 0U);
    EXPECT_EQ(second.active(), 1U);
    a.reset();
    EXPECT_EQ(second.active(), 0U);
}

TEST(ConcurrencyGateTest, ManyThreadsNeverExceedTheMaximum)
{
    ConcurrencyGate gate(3);
    std::atomic<int> inside { 0 };
    std::atomic<bool> tooMany { false };
    std::atomic<std::size_t> entered { 0 };
    {
        std::vector<std::jthread> threads;
        for (int t = 0; t < 8; ++t) {
            threads.emplace_back([&] {
                for (int i = 0; i < 10'000; ++i) {
                    Result<Pass> const pass = gate.enter();
                    if (!pass.ok()) {
                        continue;
                    }
                    ++entered;
                    if (++inside > 3) {
                        tooMany = true;
                    }
                    --inside;
                }
            });
        }
    }
    EXPECT_FALSE(tooMany);
    EXPECT_GT(entered, 0U);
    EXPECT_EQ(gate.active(), 0U);
}
