// Plan step 11: the request context and the status names. Engine core only,
// no logger.
//
// Contract: docs/interface.md, "Request context" and "Status names".

#include <hegadb/plaintext_query_engine/RequestContext.h>
#include <hegadb/plaintext_query_engine/Status.h>

#include <gtest/gtest.h>

#include <chrono>
#include <string>
#include <utility>
#include <vector>

using namespace hegadb::plaintext;

TEST(RequestContextTest, OrdinaryIdsAreKept)
{
    for (std::string const id : { "r", "query-42", "a_b.C-9", "3f2b8c1e-7d64-4c83-884e-21c85e54d19e" }) {
        EXPECT_EQ(loggableRequestId(id), id);
    }
}

TEST(RequestContextTest, LengthLimitIsSixtyFour)
{
    EXPECT_EQ(loggableRequestId(std::string(64, 'x')), std::string(64, 'x'));
    EXPECT_EQ(loggableRequestId(std::string(65, 'x')), "<invalid>");
}

TEST(RequestContextTest, AnythingElseIsInvalid)
{
    std::vector<std::string> const bad {
        "", " ", "two words", "a\nb", "a\rb", "a\tb", "id=1", "{}", "a/b", "\x1b[31m", "\xC3\xA9", std::string("a\0b", 3)
    };
    for (std::string const& id : bad) {
        EXPECT_EQ(loggableRequestId(id), "<invalid>") << ::testing::PrintToString(id);
    }
}

TEST(RequestContextTest, HoldsLoggableIdTableCountAndStart)
{
    auto const before = std::chrono::steady_clock::now();
    RequestContext const context = makeRequestContext("r1", 2);
    auto const after = std::chrono::steady_clock::now();

    EXPECT_EQ(context.requestId, "r1");
    EXPECT_EQ(context.tableCount, 2U);
    EXPECT_GE(context.start, before);
    EXPECT_LE(context.start, after);
    EXPECT_EQ(makeRequestContext("a\nb", 0).requestId, "<invalid>");
}

TEST(StatusCodeNameTest, EveryCodeHasItsName)
{
    std::vector<std::pair<StatusCode, std::string>> const names {
        { StatusCode::Ok, "Ok" },
        { StatusCode::InvalidArgument, "InvalidArgument" },
        { StatusCode::NotFound, "NotFound" },
        { StatusCode::AlreadyExists, "AlreadyExists" },
        { StatusCode::TypeMismatch, "TypeMismatch" },
        { StatusCode::ResourceExhausted, "ResourceExhausted" },
        { StatusCode::DeadlineExceeded, "DeadlineExceeded" },
        { StatusCode::Internal, "Internal" },
    };
    for (auto const& [code, name] : names) {
        EXPECT_EQ(toString(code), name);
    }
    EXPECT_EQ(toString(static_cast<StatusCode>(99)), "Unknown");
}
