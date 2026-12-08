// Tests for Status (step 3): an error code plus a message, returned instead
// of throwing.

#include <hegadb/plaintext_query_engine/Status.h>

#include <gtest/gtest.h>

#include <string>
#include <type_traits>

using hegadb::plaintext::Status;
using hegadb::plaintext::StatusCode;

namespace {

// StatusCode is a scoped enum (learncpp 13.6), never silently an int.
static_assert(std::is_enum_v<StatusCode>, "StatusCode must be an enum");
static_assert(!std::is_convertible_v<StatusCode, int>, "StatusCode must be an enum class");

// The accessors are const member functions (learncpp 14.4): they must work on
// a const Status.
static_assert(std::is_same_v<decltype(std::declval<Status const&>().ok()), bool>,
    "ok() must be a const member function returning bool");
static_assert(std::is_same_v<decltype(std::declval<Status const&>().code()), StatusCode>,
    "code() must be a const member function returning StatusCode");
static_assert(std::is_same_v<decltype(std::declval<Status const&>().message()), std::string const&>,
    "message() must be a const member function returning std::string const&");

} // namespace

TEST(StatusTest, DefaultConstructedIsOk)
{
    Status const status;

    EXPECT_TRUE(status.ok());
    EXPECT_EQ(status.code(), StatusCode::Ok);
    EXPECT_EQ(status.message(), "");
}

TEST(StatusTest, ConstructorStoresCodeAndMessage)
{
    Status const status { StatusCode::TypeMismatch, "cannot compare String with Integer" };

    EXPECT_FALSE(status.ok());
    EXPECT_EQ(status.code(), StatusCode::TypeMismatch);
    EXPECT_EQ(status.message(), "cannot compare String with Integer");
}

TEST(StatusTest, OkIsDecidedByTheCodeAlone)
{
    EXPECT_TRUE((Status { StatusCode::Ok, "" }.ok()));
}

TEST(StatusTest, EachFactorySetsItsCodeAndKeepsTheMessage)
{
    struct Case {
        Status status;
        StatusCode expected;
    };

    Case const cases[] = {
        { Status::invalidArgument("m1"), StatusCode::InvalidArgument },
        { Status::notFound("m2"), StatusCode::NotFound },
        { Status::alreadyExists("m3"), StatusCode::AlreadyExists },
        { Status::typeMismatch("m4"), StatusCode::TypeMismatch },
        { Status::resourceExhausted("m5"), StatusCode::ResourceExhausted },
        { Status::deadlineExceeded("m6"), StatusCode::DeadlineExceeded },
        { Status::internal("m7"), StatusCode::Internal },
    };

    int number = 1;
    for (Case const& c : cases) {
        std::string const expectedMessage = "m" + std::to_string(number);

        EXPECT_EQ(c.status.code(), c.expected) << "factory #" << number;
        EXPECT_EQ(c.status.message(), expectedMessage) << "factory #" << number;
        EXPECT_FALSE(c.status.ok()) << "factory #" << number;
        ++number;
    }
}

TEST(StatusTest, FactoryAcceptsAStdString)
{
    // Names and messages are passed as std::string const& (learncpp 12.6).
    std::string const column = "age";
    Status const status = Status::notFound("no column named " + column);

    EXPECT_EQ(status.message(), "no column named age");
}

TEST(StatusTest, CopyKeepsCodeAndMessage)
{
    Status const original = Status::alreadyExists("duplicate column 'id'");
    Status const copy = original; // NOLINT(performance-unnecessary-copy-initialization)

    EXPECT_EQ(copy.code(), StatusCode::AlreadyExists);
    EXPECT_EQ(copy.message(), "duplicate column 'id'");
}
