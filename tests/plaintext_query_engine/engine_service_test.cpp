// Plan step 10: the whole service. A client sends a request through gRPC to a
// server running the real handler and the real engine, in this process.
//
// Contract: docs/interface.md, "The stream" and "Mapping requests to plans".

#include <hegadb/plaintext_query_engine/service/Config.h>
#include <hegadb/plaintext_query_engine/service/EngineService.h>
#include <hegadb/transport/EngineClientTransport.h>
#include <hegadb/transport/EngineClientTransportFactory.h>
#include <hegadb/transport/EngineServerTransport.h>
#include <hegadb/transport/EngineServerTransportFactory.h>

#include "fixtures.h"
#include "service_helpers.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <future>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace hegadb::plaintext;
using namespace hegadb::transport;

class EngineServiceTest : public ::testing::Test {
protected:
    void start(service::Limits const& limits = {})
    {
        server_ = EngineServerTransportFactory::createGrpc("127.0.0.1:0");
        server_->setRequestHandler(service::makeRequestHandler(limits));
        server_->start();
        client_ = EngineClientTransportFactory::createGrpc(server_->address());
    }

    // Sends the request and checks the rules every stream must follow.
    wire::Received run(EngineRequest const& request)
    {
        wire::Received received;
        received.status = client_->executeStream(request, [&received](EngineResultBatch const& batch) {
            received.batches.push_back(batch);
            return true;
        });
        wire::expectCompleteStream(received.batches, request.requestId);
        return received;
    }

    std::unique_ptr<EngineServerTransport> server_;
    std::unique_ptr<EngineClientTransport> client_;
};

EngineRequest usersOnly()
{
    EngineRequest request;
    request.requestId = "users-only";
    request.tables = { wire::table(fixtures::usersTable()) };
    return request;
}

EngineRequest usersJoinOrders()
{
    EngineRequest request;
    request.requestId = "join";
    request.tables = { wire::table(fixtures::usersTable()), wire::table(fixtures::ordersTable()) };
    request.join = wire::join("users", "id", "orders", "user_id");
    request.projection = { "users.name", "orders.id", "orders.amount" };
    return request;
}

EngineRequest numbers(std::int64_t count)
{
    EngineTable table;
    table.name = "numbers";
    table.columns = { wire::column("n", EngineDataType::Integer, false) };
    for (std::int64_t n = 0; n < count; ++n) {
        table.rows.push_back({ wire::integer(n) });
    }
    EngineRequest request;
    request.requestId = "numbers";
    request.tables = { std::move(table) };
    return request;
}

} // namespace

TEST_F(EngineServiceTest, WholeTableComesBackUnchanged)
{
    start();
    wire::Received const received = run(usersOnly());
    ASSERT_TRUE(received.status.ok()) << received.status.message;
    EXPECT_EQ(wire::names(received.batches.back().columns), (std::vector<std::string> { "id", "name", "active" }));
    wire::expectRows(received.rows(), wire::table(fixtures::usersTable()).rows);
}

TEST_F(EngineServiceTest, JoinWithMasksOnBothTables)
{
    start();
    EngineRequest request = usersJoinOrders();
    request.masks = {
        wire::mask("users", { 1, 0, 1, 1 }),        // active: alice, carol, dave
        wire::mask("orders", { 0, 1, 0, 1, 1, 1 }), // 102, 104, 105, 106
    };
    wire::Received const received = run(request);
    ASSERT_TRUE(received.status.ok()) << received.status.message;
    // 104 is bob's (masked out), 106 has no user.
    wire::expectRows(received.rows(),
        {
            { wire::text("alice"), wire::integer(102), wire::real(100.0) },
            { wire::text("carol"), wire::integer(105), wire::real(42.0) },
        });
}

TEST_F(EngineServiceTest, NullsGoInAndComeOut)
{
    start();
    EngineRequest request;
    request.requestId = "people";
    request.tables = { wire::table(fixtures::peopleTable()) };
    wire::Received const received = run(request);
    ASSERT_TRUE(received.status.ok()) << received.status.message;
    wire::expectRows(received.rows(), wire::table(fixtures::peopleTable()).rows);
    EXPECT_FALSE(received.rows().at(1).at(1).valid) << "ben's age is NULL";
}

TEST_F(EngineServiceTest, LargeResultArrivesInSeveralBatchesInOrder)
{
    service::Limits limits;
    limits.batchSize = 100;
    start(limits);
    EngineRequest const request = numbers(1050);
    wire::Received const received = run(request);
    ASSERT_TRUE(received.status.ok()) << received.status.message;
    EXPECT_EQ(received.batches.size(), 12U) << "10 full batches, one of 50, the closing batch";
    wire::expectRows(received.rows(), request.tables[0].rows);
}

TEST_F(EngineServiceTest, NoMatchingRowStillGivesTheColumns)
{
    start();
    EngineRequest request = usersOnly();
    request.masks = { wire::mask("users", { 0, 0, 0, 0 }) };
    request.projection = { "name", "id" };
    wire::Received const received = run(request);
    ASSERT_TRUE(received.status.ok()) << received.status.message;
    ASSERT_EQ(received.batches.size(), 1U);
    std::vector<EngineColumn> const& columns = received.batches[0].columns;
    EXPECT_EQ(wire::names(columns), (std::vector<std::string> { "name", "id" }));
    EXPECT_EQ(columns.at(0).type, EngineDataType::String);
    EXPECT_EQ(columns.at(1).type, EngineDataType::Integer);
}

TEST_F(EngineServiceTest, EmptyJoinStillGivesQualifiedColumns)
{
    start();
    EngineRequest request = usersJoinOrders();
    request.masks = { wire::mask("orders", { 0, 0, 0, 0, 0, 1 }) }; // only the orphan, 106
    wire::Received const received = run(request);
    ASSERT_TRUE(received.status.ok()) << received.status.message;
    ASSERT_EQ(received.batches.size(), 1U);
    EXPECT_EQ(wire::names(received.batches[0].columns), request.projection);
}

// ---------------------------------------------------------------------------
// Bad requests: a status, not an exception, and the server lives on
// ---------------------------------------------------------------------------

TEST_F(EngineServiceTest, InvalidPlanGivesItsStatusAndTheServerKeepsRunning)
{
    start();
    EngineRequest bad = usersOnly();
    bad.projection = { "email" };
    wire::Received const received = run(bad);
    EXPECT_EQ(received.status.code, EngineStatusCode::NotFound);
    EXPECT_NE(received.status.message.find("email"), std::string::npos) << received.status.message;
    EXPECT_EQ(received.batches.size(), 1U);

    EXPECT_TRUE(run(usersOnly()).status.ok());
}

TEST_F(EngineServiceTest, MaskOfTheWrongLengthIsInvalid)
{
    start();
    EngineRequest request = usersOnly();
    request.masks = { wire::mask("users", { 1, 1 }) };
    EXPECT_EQ(run(request).status.code, EngineStatusCode::InvalidArgument);
}

TEST_F(EngineServiceTest, JoinKeysOfDifferentTypesArriveAsTypeMismatch)
{
    start();
    EngineRequest request = usersJoinOrders();
    request.join = wire::join("users", "name", "orders", "user_id");
    EXPECT_EQ(run(request).status.code, EngineStatusCode::TypeMismatch);
}

TEST_F(EngineServiceTest, RequestTheMapperRejectsGetsAClosingBatchToo)
{
    start();
    EngineRequest request = usersOnly();
    request.tables.push_back(request.tables[0]);
    EXPECT_EQ(run(request).status.code, EngineStatusCode::AlreadyExists);
}

TEST_F(EngineServiceTest, TooManyInputRowsAreRefused)
{
    service::Limits limits;
    limits.maxInputRows = 10;
    start(limits);
    EXPECT_TRUE(run(numbers(10)).status.ok());
    EXPECT_EQ(run(numbers(11)).status.code, EngineStatusCode::ResourceExhausted);
}

TEST_F(EngineServiceTest, EmptyRequestIsInvalid)
{
    start();
    EngineRequest request;
    request.requestId = "empty";
    EXPECT_EQ(run(request).status.code, EngineStatusCode::InvalidArgument);
}

// ---------------------------------------------------------------------------
// The handler without a network
// ---------------------------------------------------------------------------

TEST(EngineServiceHandlerTest, StopsWhenTheWriterReturnsFalse)
{
    service::Limits limits;
    limits.batchSize = 1;
    int writes = 0;
    service::makeRequestHandler(limits)(numbers(50), [&writes](EngineResultBatch const&) {
        ++writes;
        return writes < 3;
    });
    EXPECT_EQ(writes, 3) << "no write after the one that failed, not even a closing batch";
}

TEST(EngineServiceHandlerTest, OneHandlerServesManyThreads)
{
    auto const handler = service::makeRequestHandler(service::Limits {});
    std::vector<std::future<std::size_t>> results;
    for (int i = 0; i < 8; ++i) {
        results.push_back(std::async(std::launch::async, [&handler] {
            std::size_t rows = 0;
            handler(usersJoinOrders(), [&rows](EngineResultBatch const& batch) {
                rows += batch.rows.size();
                return true;
            });
            return rows;
        }));
    }
    for (std::future<std::size_t>& result : results) {
        EXPECT_EQ(result.get(), 5U);
    }
}
