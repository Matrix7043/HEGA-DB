// Plan step 12: the service's caps, its shared resources and the client's
// timeout, with the real handler and in part through real gRPC.
//
// Contract: docs/interface.md, "Limits and timeouts".

#include <hegadb/plaintext_query_engine/MemoryBudget.h>
#include <hegadb/plaintext_query_engine/Value.h>
#include <hegadb/plaintext_query_engine/service/Config.h>
#include <hegadb/plaintext_query_engine/service/EngineService.h>
#include <hegadb/plaintext_query_engine/service/RequestMapper.h>
#include <hegadb/transport/EngineClientTransport.h>
#include <hegadb/transport/EngineClientTransportFactory.h>
#include <hegadb/transport/EngineServerTransport.h>
#include <hegadb/transport/EngineServerTransportFactory.h>

#include "fixtures.h"
#include "log_capture.h"
#include "service_helpers.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <future>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using namespace hegadb::plaintext;
using namespace hegadb::transport;
using namespace std::chrono_literals;
using service::EngineResources;

constexpr std::size_t kCell = sizeof(Value);

static_assert(std::is_same_v<service::Limits, hegadb::plaintext::Limits>, "one type, not two");

EngineTable sameKey(std::string const& name, std::size_t rows)
{
    EngineTable table;
    table.name = name;
    table.columns = { wire::column("k", EngineDataType::Integer, false) };
    for (std::size_t n = 0; n < rows; ++n) {
        table.rows.push_back({ wire::integer(1) });
    }
    return table;
}

EngineRequest requestFor(std::vector<EngineTable> tables)
{
    EngineRequest request;
    request.requestId = "r1";
    request.tables = std::move(tables);
    return request;
}

// rows x rows result rows of 2 cells.
EngineRequest crossJoin(std::size_t rows)
{
    EngineRequest request = requestFor({ sameKey("l", rows), sameKey("r", rows) });
    request.join = wire::join("l", "k", "r", "k");
    return request;
}

// A handler with resources the test can look at.
struct Service {
    explicit Service(Limits const& limits)
        : resources(std::make_shared<EngineResources>(limits))
        , handler(service::makeRequestHandler(limits, resources))
    {
    }

    wire::Received run(EngineRequest const& request) const
    {
        wire::Received received;
        handler(request, [&received](EngineResultBatch const& batch) {
            received.batches.push_back(batch);
            received.status = batch.status;
            return true;
        });
        wire::expectCompleteStream(received.batches, request.requestId);
        expectIdle();
        return received;
    }

    // Nothing may be left behind once no request is running.
    void expectIdle() const
    {
        EXPECT_EQ(resources->memory.bytesInUse(), 0U);
        EXPECT_EQ(resources->gate.active(), 0U);
    }

    std::shared_ptr<EngineResources> resources;
    EngineServerTransport::RequestHandler handler;
};

EngineStatusCode codeOf(Limits const& limits, EngineRequest const& request)
{
    return Service(limits).run(request).status.code;
}

} // namespace

// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------

TEST(InputBytesTest, SameRuleAsTheEnginesTables)
{
    EngineRequest request = requestFor({ wire::table(fixtures::peopleTable()), wire::table(fixtures::ordersTable()) });
    EXPECT_EQ(service::inputBytes(request), estimatedBytes(fixtures::peopleTable()) + estimatedBytes(fixtures::ordersTable()));
    request.masks = { wire::mask("orders", { 1, 0, 1 }) };
    EXPECT_EQ(service::inputBytes(request), estimatedBytes(fixtures::peopleTable()) + estimatedBytes(fixtures::ordersTable()) + 3);
    EXPECT_EQ(service::inputBytes(EngineRequest { }), 0U);
}

TEST(InputBytesTest, DataOfANullIsntCounted)
{
    EngineValue value = wire::text(std::string(500, 'x'));
    EngineTable table;
    table.name = "t";
    table.columns = { wire::column("c", EngineDataType::String) };
    table.rows = { { value } };
    EXPECT_EQ(service::inputBytes(requestFor({ table })), kCell + 500);
    table.rows[0][0].valid = false;
    EXPECT_EQ(service::inputBytes(requestFor({ table })), kCell);
}

TEST(ServiceLimitsTest, InputBytes)
{
    EngineRequest const request = requestFor({ sameKey("a", 10) });
    Limits limits;
    limits.maxInputBytes = 10 * kCell;
    EXPECT_EQ(codeOf(limits, request), EngineStatusCode::Ok) << "exactly at the limit";
    limits.maxInputBytes -= 1;
    EXPECT_EQ(codeOf(limits, request), EngineStatusCode::ResourceExhausted);
}

TEST(ServiceLimitsTest, InputBytesCoverAllTablesAndMasks)
{
    EngineRequest request = crossJoin(5);
    request.masks = { wire::mask("l", { 1, 1, 1, 1, 1 }) };
    Limits limits;
    limits.maxInputBytes = 10 * kCell + 5;
    EXPECT_EQ(codeOf(limits, request), EngineStatusCode::Ok);
    limits.maxInputBytes -= 1;
    EXPECT_EQ(codeOf(limits, request), EngineStatusCode::ResourceExhausted);
}

// The mapper names a duplicate table only after looking at the tables, so
// ResourceExhausted shows that the limit was checked first.
TEST(ServiceLimitsTest, InputIsCheckedBeforeAnythingIsCopied)
{
    EngineRequest const request = requestFor({ sameKey("a", 10), sameKey("a", 10) });
    Limits limits;
    EXPECT_EQ(service::toPlan(request, limits).status().code(), StatusCode::AlreadyExists);
    limits.maxInputBytes = 1;
    EXPECT_EQ(service::toPlan(request, limits).status().code(), StatusCode::ResourceExhausted);
}

// ---------------------------------------------------------------------------
// Result
// ---------------------------------------------------------------------------

TEST(ServiceLimitsTest, ResultRows)
{
    Limits limits;
    limits.batchSize = 4;
    limits.maxResultRows = 100;
    wire::Received const exact = Service(limits).run(crossJoin(10));
    EXPECT_TRUE(exact.status.ok()) << exact.status.message;
    EXPECT_EQ(exact.rows().size(), 100U);

    limits.maxResultRows = 99;
    wire::Received const over = Service(limits).run(crossJoin(10));
    EXPECT_EQ(over.status.code, EngineStatusCode::ResourceExhausted);
    EXPECT_LE(over.rows().size(), 99U) << "the batch that goes over must not be sent";
}

TEST(ServiceLimitsTest, ResultBytes)
{
    Limits limits;
    limits.batchSize = 4;
    limits.maxResultBytes = 100 * 2 * kCell;
    EXPECT_TRUE(Service(limits).run(crossJoin(10)).status.ok());

    limits.maxResultBytes -= 1;
    wire::Received const over = Service(limits).run(crossJoin(10));
    EXPECT_EQ(over.status.code, EngineStatusCode::ResourceExhausted);
    EXPECT_LE(over.rows().size(), 99U);
}

TEST(ServiceLimitsTest, ResultLimitCountsWhatIsLeftAfterTheMask)
{
    EngineRequest request = requestFor({ sameKey("a", 10) });
    request.masks = { wire::mask("a", { 1, 0, 0, 0, 0, 0, 0, 0, 0, 1 }) };
    Limits limits;
    limits.maxResultRows = 2;
    EXPECT_EQ(codeOf(limits, request), EngineStatusCode::Ok);
}

// ---------------------------------------------------------------------------
// Time
// ---------------------------------------------------------------------------

TEST(ServiceTimeoutTest, SlowQueryIsDeadlineExceeded)
{
    Limits limits;
    limits.queryTimeout = 50ms;
    limits.maxResultRows = 100'000'000;
    limits.maxResultBytes = 100'000'000'000;
    limits.memoryBudgetBytes = 100'000'000'000;
    limits.batchSize = 2000;
    wire::Received const received = Service(limits).run(crossJoin(1500)); // over two million rows
    EXPECT_EQ(received.status.code, EngineStatusCode::DeadlineExceeded);
    EXPECT_TRUE(received.rows().empty());
}

TEST(ServiceTimeoutTest, SoonerOfClientAndService)
{
    EngineRequest request = requestFor({ sameKey("a", 3) });
    Limits limits;
    limits.queryTimeout = 1h;
    EXPECT_EQ(codeOf(limits, request), EngineStatusCode::Ok);
    request.timeout = 0ms;
    EXPECT_EQ(codeOf(limits, request), EngineStatusCode::DeadlineExceeded) << "the client's is sooner";
    request.timeout = 1h;
    EXPECT_EQ(codeOf(limits, request), EngineStatusCode::Ok);

    limits.queryTimeout = 0ms;
    EXPECT_EQ(codeOf(limits, request), EngineStatusCode::DeadlineExceeded) << "a client can't raise the service's";
}

// ---------------------------------------------------------------------------
// Shared resources
// ---------------------------------------------------------------------------

TEST(ServiceLimitsTest, ConcurrentQueries)
{
    Limits limits;
    limits.maxConcurrentQueries = 1;
    Service const service(limits);

    std::promise<void> started;
    std::promise<void> mayEnd;
    std::jthread const first([&] {
        service.handler(requestFor({ sameKey("a", 1) }), [&](EngineResultBatch const& batch) {
            if (!batch.lastBatch) {
                started.set_value();
                mayEnd.get_future().wait_for(10s);
            }
            return true;
        });
    });
    // With a time limit: if the first query is refused by mistake, the test
    // must fail, not hang.
    EXPECT_EQ(started.get_future().wait_for(10s), std::future_status::ready);
    EXPECT_EQ(service.resources->gate.active(), 1U);

    std::vector<EngineResultBatch> batches;
    service.handler(requestFor({ sameKey("a", 1) }), [&batches](EngineResultBatch const& batch) {
        batches.push_back(batch);
        return true;
    });
    mayEnd.set_value();
    wire::expectCompleteStream(batches, "r1");
    ASSERT_EQ(batches.size(), 1U);
    EXPECT_EQ(batches[0].status.code, EngineStatusCode::ResourceExhausted);
}

TEST(ServiceLimitsTest, GateComesBeforeTheRequestIsLookedAt)
{
    Limits limits;
    limits.maxConcurrentQueries = 1;
    Service const service(limits);
    auto const pass = service.resources->gate.enter();
    ASSERT_TRUE(pass.ok());
    EngineStatus status;
    service.handler(EngineRequest { }, [&status](EngineResultBatch const& batch) {
        status = batch.status;
        return true;
    });
    EXPECT_EQ(status.code, EngineStatusCode::ResourceExhausted) << "an empty request is InvalidArgument otherwise";
}

TEST(ServiceLimitsTest, MemoryBudget)
{
    EngineRequest const request = requestFor({ sameKey("a", 10) });
    Limits limits;
    limits.memoryBudgetBytes = 20 * kCell; // the input, and the one batch being sent
    EXPECT_EQ(codeOf(limits, request), EngineStatusCode::Ok);
    limits.memoryBudgetBytes = 20 * kCell - 1;
    EXPECT_EQ(codeOf(limits, request), EngineStatusCode::ResourceExhausted);
    limits.memoryBudgetBytes = 10 * kCell - 1;
    EXPECT_EQ(codeOf(limits, request), EngineStatusCode::ResourceExhausted);
}

TEST(ServiceLimitsTest, HugeJoinIsRefusedInsteadOfCrashing)
{
    Limits limits;
    limits.memoryBudgetBytes = 20'000'000;
    limits.batchSize = 2000;
    wire::Received const received = Service(limits).run(crossJoin(1500));
    EXPECT_EQ(received.status.code, EngineStatusCode::ResourceExhausted);
}

TEST(ServiceLimitsTest, ReservesInputAndTheBatchBeingSent)
{
    Service const service { Limits { } };
    std::vector<std::size_t> inUse;
    service.handler(requestFor({ sameKey("a", 10) }), [&](EngineResultBatch const&) {
        inUse.push_back(service.resources->memory.bytesInUse());
        return true;
    });
    EXPECT_EQ(inUse, (std::vector<std::size_t> { 20 * kCell, 10 * kCell }));
}

TEST(ServiceLimitsTest, NothingIsLeftHoweverARequestEnds)
{
    Limits limits;
    limits.batchSize = 2;
    Service const service(limits);

    service.handler(crossJoin(5), [](EngineResultBatch const&) { return false; });
    service.expectIdle();
    EXPECT_THROW(service.handler(crossJoin(5), [](EngineResultBatch const&) -> bool { throw std::runtime_error("boom"); }), std::runtime_error);
    service.expectIdle();

    EngineRequest invalid = crossJoin(5);
    invalid.projection = { "l.nope" };
    EXPECT_EQ(service.run(invalid).status.code, EngineStatusCode::NotFound); // run() checks too
    EXPECT_EQ(service.run(requestFor({ sameKey("a", 1), sameKey("a", 1) })).status.code, EngineStatusCode::AlreadyExists);
    EXPECT_TRUE(service.run(crossJoin(5)).status.ok()) << "and the next request works";
}

// Eight clients, a budget for about two of them. Whatever happens, the budget
// holds, every client gets a proper answer, and nothing is left at the end.
TEST(ServiceLimitsTest, ConcurrentQueriesNeverExceedTheBudget)
{
    Limits limits;
    limits.batchSize = 8;
    limits.memoryBudgetBytes = 2 * (40 + 20 + 8 * 20 * 2 + 8 * 20 * 2) * kCell;
    Service const service(limits);

    std::atomic<bool> exceeded { false };
    std::atomic<int> succeeded { 0 };
    std::atomic<int> refused { 0 };
    std::atomic<int> other { 0 };
    {
        std::vector<std::jthread> clients;
        for (int c = 0; c < 8; ++c) {
            clients.emplace_back([&] {
                for (int i = 0; i < 40; ++i) {
                    EngineStatus status;
                    std::size_t rows = 0;
                    service.handler(crossJoin(20), [&](EngineResultBatch const& batch) {
                        if (service.resources->memory.bytesInUse() > limits.memoryBudgetBytes) {
                            exceeded = true;
                        }
                        rows += batch.rows.size();
                        status = batch.status;
                        std::this_thread::yield();
                        return true;
                    });
                    if (status.ok() && rows == 400) {
                        ++succeeded;
                    } else if (status.code == EngineStatusCode::ResourceExhausted) {
                        ++refused;
                    } else {
                        ++other;
                    }
                }
            });
        }
    }
    EXPECT_FALSE(exceeded);
    EXPECT_EQ(other, 0) << "either the whole result or ResourceExhausted";
    EXPECT_GT(succeeded, 0);
    EXPECT_EQ(succeeded + refused, 320);
    service.expectIdle();
}

TEST(ServiceLimitsTest, RefusalIsLoggedWithItsCodeOnly)
{
    Limits limits;
    limits.maxInputBytes = 1;
    hegadb::plaintext::testing_support::LogCapture capture;
    service::makeRequestHandler(limits)(requestFor({ sameKey("a", 2) }), [](EngineResultBatch const&) { return true; });
    capture.finish();
    std::vector<std::string> const lines = capture.lines();
    ASSERT_EQ(lines.size(), 3U);
    EXPECT_EQ(lines[1], "[warning] request=r1 event=failed status=ResourceExhausted rows_out=0 batches=0");
}

// ---------------------------------------------------------------------------
// The client's timeout, through gRPC
// ---------------------------------------------------------------------------

namespace {

class ClientTimeoutTest : public ::testing::Test {
protected:
    void start(EngineServerTransport::RequestHandler handler)
    {
        server_ = EngineServerTransportFactory::createGrpc("127.0.0.1:0");
        server_->setRequestHandler(std::move(handler));
        server_->start();
        client_ = EngineClientTransportFactory::createGrpc(server_->address());
    }

    // The timeout the server's handler saw for a client that set this one.
    std::optional<std::chrono::milliseconds> seenFor(std::optional<std::chrono::milliseconds> timeout)
    {
        std::optional<std::chrono::milliseconds> seen;
        start([&seen](EngineRequest const& request, EngineBatchWriter const& write) {
            seen = request.timeout;
            EngineResultBatch closing;
            closing.lastBatch = true;
            write(closing);
        });
        EngineRequest request;
        request.timeout = timeout;
        EXPECT_TRUE(client_->executeStream(request, [](EngineResultBatch const&) { return true; }).ok());
        server_->shutdown();
        return seen;
    }

    std::unique_ptr<EngineServerTransport> server_;
    std::unique_ptr<EngineClientTransport> client_;
};

} // namespace

TEST_F(ClientTimeoutTest, NoTimeoutArrivesAsNone)
{
    EXPECT_FALSE(seenFor(std::nullopt).has_value());
}

TEST_F(ClientTimeoutTest, ServerSeesTheTimeThatIsLeft)
{
    auto const seen = seenFor(60s);
    ASSERT_TRUE(seen.has_value());
    EXPECT_LE(*seen, 61s); // gRPC rounds up a little
    EXPECT_GT(*seen, 30s);
}

TEST_F(ClientTimeoutTest, HugeTimeoutDoesntOverflow)
{
    auto const seen = seenFor(std::chrono::milliseconds::max());
    EXPECT_TRUE(!seen.has_value() || *seen > 1h);
}

TEST_F(ClientTimeoutTest, SilentServerGivesDeadlineExceeded)
{
    std::promise<void> clientDone;
    start([done = clientDone.get_future().share()](EngineRequest const&, EngineBatchWriter const&) { done.wait_for(10s); });
    EngineRequest request;
    request.timeout = 200ms;
    EngineStatus const status = client_->executeStream(request, [](EngineResultBatch const&) { return true; });
    clientDone.set_value();
    EXPECT_EQ(status.code, EngineStatusCode::DeadlineExceeded) << "returned, not thrown";
}

TEST_F(ClientTimeoutTest, EngineStopsWhenTheClientsTimeIsUp)
{
    Limits limits;
    limits.batchSize = 2000;
    limits.maxResultRows = 100'000'000;
    limits.maxResultBytes = 100'000'000'000;
    limits.memoryBudgetBytes = 100'000'000'000;
    limits.queryTimeout = 1h;
    auto const resources = std::make_shared<EngineResources>(limits);
    start(service::makeRequestHandler(limits, resources));

    EngineRequest request = crossJoin(1500);
    request.timeout = 100ms;
    EngineStatus const status = client_->executeStream(request, [](EngineResultBatch const&) { return true; });
    EXPECT_EQ(status.code, EngineStatusCode::DeadlineExceeded);

    server_->shutdown(); // waits for the handler
    EXPECT_EQ(resources->memory.bytesInUse(), 0U);
    EXPECT_EQ(resources->gate.active(), 0U);
}
