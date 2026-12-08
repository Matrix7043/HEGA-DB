// Tests for Result<T> (step 3): holds a value or a non-ok Status, never both.
//
// Result.h is provided by Claude. These tests pin down its behaviour so you
// can check your understanding of each line against what it actually does.

#include <hegadb/plaintext_query_engine/Result.h>
#include <hegadb/plaintext_query_engine/Status.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <string>
#include <type_traits>
#include <vector>

using hegadb::plaintext::Result;
using hegadb::plaintext::Status;
using hegadb::plaintext::StatusCode;

namespace {

// Both constructors are implicit on purpose, so functions can `return` either.
static_assert(std::is_convertible_v<int, Result<int>>, "Result<T> must convert from T");
static_assert(std::is_convertible_v<Status, Result<int>>, "Result<T> must convert from Status");

// The two ways a function produces a Result<int>: returning a value or an error.
Result<int> parsePositive(int input)
{
    if (input <= 0) {
        return Status::invalidArgument("expected a positive number");
    }
    return input;
}

} // namespace

TEST(ResultTest, HoldsAValue)
{
    Result<int> const result = parsePositive(42);

    ASSERT_TRUE(result.ok());
    EXPECT_EQ(result.value(), 42);
}

TEST(ResultTest, HoldsAnError)
{
    Result<int> const result = parsePositive(-1);

    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(result.status().message(), "expected a positive number");
}

TEST(ResultTest, NeverBothValueAndError)
{
    // ok() and status().ok() always agree: a Result with a value reports an OK
    // status, and a Result with an error reports a non-OK one.
    Result<int> const success = parsePositive(7);
    Result<int> const failure = parsePositive(0);

    EXPECT_TRUE(success.ok());
    EXPECT_TRUE(success.status().ok());

    EXPECT_FALSE(failure.ok());
    EXPECT_FALSE(failure.status().ok());
}

TEST(ResultTest, WorksWithClassTypes)
{
    Result<std::string> const text = std::string { "hello" };
    Result<std::vector<int>> const numbers = std::vector<int> { 1, 2, 3 };

    ASSERT_TRUE(text.ok());
    EXPECT_EQ(text.value(), "hello");
    ASSERT_TRUE(numbers.ok());
    EXPECT_EQ(numbers.value().size(), 3u);
}

TEST(ResultTest, NonConstValueCanBeModified)
{
    Result<std::string> result = std::string { "abc" };

    result.value() += "def";

    EXPECT_EQ(result.value(), "abcdef");
}

TEST(ResultTest, ErrorOfAnyCodeIsKept)
{
    Result<std::size_t> const result = Status::notFound("no column named 'x'");

    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::NotFound);
    EXPECT_EQ(result.status().message(), "no column named 'x'");
}

#ifndef NDEBUG

TEST(ResultDeathTest, ValueOfAFailedResultTripsTheAssert)
{
    Result<int> const result = Status::internal("boom");

    EXPECT_DEATH(static_cast<void>(result.value()), "");
}

TEST(ResultDeathTest, BuildingFromAnOkStatusTripsTheAssert)
{
    EXPECT_DEATH(Result<int> { Status {} }, "");
}

#else

TEST(ResultTest, OkStatusBecomesInternalErrorInReleaseBuilds)
{
    // Without asserts, the invariant still holds: a Result that holds a Status
    // holds an error.
    Result<int> const result { Status {} };

    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::Internal);
}

#endif
