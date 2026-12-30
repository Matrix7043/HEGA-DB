// Plan step 12: Deadline.
//
// Contract: docs/interface.md, "Deadline". No test sleeps: a deadline in the
// past has expired, one an hour away hasn't.

#include <hegadb/plaintext_query_engine/Deadline.h>
#include <hegadb/plaintext_query_engine/Status.h>

#include <gtest/gtest.h>

#include <chrono>
#include <type_traits>

namespace {

using namespace hegadb::plaintext;
using namespace std::chrono_literals;

using Clock = Deadline::Clock;

static_assert(Clock::is_steady, "the time of day can jump");
static_assert(!std::is_convertible_v<Clock::time_point, Deadline>, "the constructor must be explicit");

} // namespace

TEST(DeadlineTest, DefaultNeverExpires)
{
    EXPECT_FALSE(Deadline().expired());
    EXPECT_TRUE(Deadline().check().ok());
}

TEST(DeadlineTest, ExpiresAtItsMoment)
{
    EXPECT_TRUE(Deadline(Clock::now() - 1ms).expired());
    EXPECT_TRUE(Deadline(Clock::now()).expired()) << "from the moment itself on";
    EXPECT_FALSE(Deadline(Clock::now() + 1h).expired());
}

TEST(DeadlineTest, CheckSaysDeadlineExceeded)
{
    EXPECT_EQ(Deadline(Clock::now() - 1ms).check().code(), StatusCode::DeadlineExceeded);
    EXPECT_TRUE(Deadline(Clock::now() + 1h).check().ok());
}

TEST(DeadlineTest, AfterCountsFromTheStart)
{
    EXPECT_FALSE(Deadline::after(Clock::now(), 1h).expired());
    EXPECT_TRUE(Deadline::after(Clock::now() - 2h, std::chrono::milliseconds(1h)).expired())
        << "from start, not from now";
}

TEST(DeadlineTest, ZeroAndNegativeTimeoutsHaveExpired)
{
    EXPECT_TRUE(Deadline::after(Clock::now(), 0ms).expired());
    EXPECT_TRUE(Deadline::after(Clock::now(), -1ms).expired());
    EXPECT_TRUE(Deadline::after(Clock::now(), std::chrono::milliseconds::min()).expired());
}

TEST(DeadlineTest, HugeTimeoutNeverExpires)
{
    // More nanoseconds than fit into the clock: a plain start + timeout
    // overflows and lands in the past.
    EXPECT_FALSE(Deadline::after(Clock::now(), std::chrono::milliseconds::max()).expired());
    EXPECT_FALSE(Deadline::after(Clock::now(), std::chrono::years(1000)).expired());
}

TEST(DeadlineTest, SoonerPicksTheEarlierOne)
{
    Deadline const past(Clock::now() - 1ms);
    Deadline const future(Clock::now() + 1h);
    EXPECT_TRUE(Deadline::sooner(past, future).expired());
    EXPECT_TRUE(Deadline::sooner(future, past).expired());
    EXPECT_TRUE(Deadline::sooner(Deadline(), past).expired());
    EXPECT_FALSE(Deadline::sooner(future, Deadline()).expired());
}
