// Plan step 10: the engine transport on its own, with fake handlers. No query
// engine runs here. A real gRPC server and client talk over localhost.
//
// Contract: docs/interface.md, "Transport interfaces" and "The stream".

#include <hegadb/transport/EngineClientTransport.h>
#include <hegadb/transport/EngineClientTransportFactory.h>
#include <hegadb/transport/EngineServerTransport.h>
#include <hegadb/transport/EngineServerTransportFactory.h>
#include <hegadb/transport/types/EngineTypes.h>

// These are the headers callers include. protobuf and gRPC must not come
// along: they belong in transport/grpc/ and src/grpc/ only.
#if defined(GOOGLE_PROTOBUF_MESSAGE_H__) || defined(GOOGLE_PROTOBUF_MESSAGE_LITE_H__)
#error "a public engine transport header includes protobuf"
#endif
#if defined(GRPCPP_GRPCPP_H) || defined(GRPCPP_SERVER_H) || defined(GRPCPP_CHANNEL_H) || defined(GRPCPP_SUPPORT_STATUS_H)
#error "a public engine transport header includes gRPC"
#endif

#include "service_helpers.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using namespace hegadb::transport;
namespace wire = hegadb::plaintext::wire;

static_assert(std::is_same_v<EngineBatchWriter, std::function<bool(EngineResultBatch const&)>>);
static_assert(std::is_same_v<EngineServerTransport::RequestHandler, std::function<void(EngineRequest const&, EngineBatchWriter)>>);
static_assert(std::is_same_v<EngineClientTransport::BatchCallback, std::function<bool(EngineResultBatch const&)>>);
static_assert(std::has_virtual_destructor_v<EngineServerTransport>);
static_assert(std::has_virtual_destructor_v<EngineClientTransport>);

// Port 0: the system picks a free one, so tests can run in parallel.
constexpr char const* kAnyPort = "127.0.0.1:0";

std::unique_ptr<EngineServerTransport> startServer(EngineServerTransport::RequestHandler handler)
{
    auto server = EngineServerTransportFactory::createGrpc(kAnyPort);
    server->setRequestHandler(std::move(handler));
    server->start();
    return server;
}

wire::Received call(std::string const& address, EngineRequest const& request)
{
    auto client = EngineClientTransportFactory::createGrpc(address);
    wire::Received received;
    received.status = client->executeStream(request, [&](EngineResultBatch const& batch) {
        received.batches.push_back(batch);
        return true;
    });
    return received;
}

EngineResultBatch closing(EngineStatus status = {})
{
    EngineResultBatch batch;
    batch.lastBatch = true;
    batch.status = std::move(status);
    return batch;
}

EngineResultBatch numbered(std::int64_t n)
{
    EngineResultBatch batch;
    batch.columns = { wire::column("n", EngineDataType::Integer) };
    batch.rows = { { wire::integer(n) } };
    return batch;
}

EngineRequest named(std::string id)
{
    EngineRequest request;
    request.requestId = std::move(id);
    return request;
}

// Sends the request through gRPC and returns what the handler was given.
EngineRequest throughTheWire(EngineRequest const& request)
{
    EngineRequest seen;
    auto server = startServer([&seen](EngineRequest const& r, EngineBatchWriter const& write) {
        seen = r;
        write(closing());
    });
    EXPECT_TRUE(call(server->address(), request).status.ok());
    server->shutdown();
    return seen;
}

} // namespace

// ---------------------------------------------------------------------------
// Requests: every field survives the trip
// ---------------------------------------------------------------------------

TEST(EngineTransportRequestTest, RequestIdArrives)
{
    EXPECT_EQ(throughTheWire(named("query-42")).requestId, "query-42");
}

TEST(EngineTransportRequestTest, TableNameAndColumnsArrive)
{
    EngineRequest request;
    EngineTable table;
    table.name = "t";
    table.columns = {
        wire::column("i", EngineDataType::Integer, false),
        wire::column("f", EngineDataType::Float),
        wire::column("s", EngineDataType::String, false),
        wire::column("b", EngineDataType::Boolean),
    };
    request.tables = { table };

    EngineRequest const seen = throughTheWire(request);
    ASSERT_EQ(seen.tables.size(), 1U);
    EXPECT_EQ(seen.tables[0].name, "t");
    ASSERT_EQ(seen.tables[0].columns.size(), 4U);
    for (std::size_t i = 0; i < 4; ++i) {
        EXPECT_EQ(seen.tables[0].columns[i].name, table.columns[i].name);
        EXPECT_EQ(seen.tables[0].columns[i].type, table.columns[i].type) << i;
        EXPECT_EQ(seen.tables[0].columns[i].nullable, table.columns[i].nullable) << i;
    }
}

TEST(EngineTransportRequestTest, ValuesArriveExactly)
{
    EngineRequest request;
    EngineTable table;
    table.name = "t";
    table.rows = {
        { wire::integer(std::numeric_limits<std::int64_t>::min()), wire::integer(std::numeric_limits<std::int64_t>::max()) },
        { wire::real(0.1), wire::real(std::numeric_limits<double>::infinity()) },
        { wire::text("h\xC3\xA9llo"), wire::text("a'b\nc") },
        { wire::boolean(true), wire::boolean(false) },
    };
    request.tables = { table };

    EngineRequest const seen = throughTheWire(request);
    ASSERT_EQ(seen.tables.size(), 1U);
    wire::expectRows(seen.tables[0].rows, table.rows);
}

// protobuf doesn't send default values, so 0, "" and false are the ones that
// get lost or turn into NULL when the oneof isn't read by its case.
TEST(EngineTransportRequestTest, ZeroEmptyAndFalseAreNotNull)
{
    EngineRequest request;
    EngineTable table;
    table.name = "t";
    table.rows = { { wire::integer(0), wire::real(0.0), wire::text(""), wire::boolean(false) } };
    request.tables = { table };

    EngineRequest const seen = throughTheWire(request);
    ASSERT_EQ(seen.tables.size(), 1U);
    wire::expectRows(seen.tables[0].rows, table.rows);
}

// The engine's String is bytes. A protobuf `string` field refuses anything
// that isn't UTF-8, and the whole call fails.
TEST(EngineTransportRequestTest, TextThatIsNotUtf8Arrives)
{
    EngineRequest request;
    EngineTable table;
    table.name = "t";
    table.rows = { { wire::text("\xFF\xFE"), wire::text(std::string("a\0b", 3)) } };
    request.tables = { table };

    EngineRequest const seen = throughTheWire(request);
    ASSERT_EQ(seen.tables.size(), 1U);
    wire::expectRows(seen.tables[0].rows, table.rows);
}

TEST(EngineTransportRequestTest, ValidityFlagOffArrivesAsNull)
{
    EngineRequest request;
    EngineTable table;
    table.name = "t";
    EngineValue offWithData = wire::integer(7);
    offWithData.valid = false;
    table.rows = { { wire::null(), wire::integer(1), offWithData } };
    request.tables = { table };

    EngineRequest const seen = throughTheWire(request);
    ASSERT_EQ(seen.tables.size(), 1U);
    wire::expectRows(seen.tables[0].rows, { { wire::null(), wire::integer(1), wire::null() } });
}

// The transport doesn't judge: a valid value without data is the service's to
// reject, so it must arrive as it was sent, not as NULL and not as 0.
TEST(EngineTransportRequestTest, ValidValueWithoutDataArrivesAsSent)
{
    EngineRequest request;
    EngineTable table;
    table.name = "t";
    EngineValue broken;
    broken.valid = true;
    table.rows = { { broken } };
    request.tables = { table };

    EngineRequest const seen = throughTheWire(request);
    ASSERT_EQ(seen.tables.size(), 1U);
    ASSERT_EQ(seen.tables[0].rows.size(), 1U);
    ASSERT_EQ(seen.tables[0].rows[0].size(), 1U);
    EXPECT_TRUE(seen.tables[0].rows[0][0].valid);
    EXPECT_TRUE(std::holds_alternative<std::monostate>(seen.tables[0].rows[0][0].data));
}

TEST(EngineTransportRequestTest, MasksArrive)
{
    EngineRequest request;
    request.masks = { wire::mask("a", { 1, 0, 255 }), wire::mask("b", {}) };

    EngineRequest const seen = throughTheWire(request);
    ASSERT_EQ(seen.masks.size(), 2U);
    EXPECT_EQ(seen.masks[0].table, "a");
    EXPECT_EQ(seen.masks[0].flags, (std::vector<std::uint8_t> { 1, 0, 255 }));
    EXPECT_EQ(seen.masks[1].table, "b");
    EXPECT_TRUE(seen.masks[1].flags.empty());
}

TEST(EngineTransportRequestTest, JoinAndProjectionArrive)
{
    EngineRequest request;
    request.join = wire::join("users", "id", "orders", "user_id");
    request.projection = { "users.name", "orders.amount" };

    EngineRequest const seen = throughTheWire(request);
    ASSERT_TRUE(seen.join.has_value());
    EXPECT_EQ(seen.join->leftTable, "users");
    EXPECT_EQ(seen.join->leftColumn, "id");
    EXPECT_EQ(seen.join->rightTable, "orders");
    EXPECT_EQ(seen.join->rightColumn, "user_id");
    EXPECT_EQ(seen.projection, request.projection);
}

TEST(EngineTransportRequestTest, NoJoinArrivesAsNoJoin)
{
    EXPECT_FALSE(throughTheWire(named("r")).join.has_value());
}

// ---------------------------------------------------------------------------
// Results
// ---------------------------------------------------------------------------

TEST(EngineTransportStreamTest, EveryFieldOfABatchArrives)
{
    EngineResultBatch sent;
    sent.requestId = "r1";
    sent.columns = { wire::column("users.id", EngineDataType::Integer, false), wire::column("users.name", EngineDataType::String) };
    sent.rows = { { wire::integer(1), wire::text("alice") }, { wire::integer(2), wire::null() } };

    auto server = startServer([&sent](EngineRequest const&, EngineBatchWriter const& write) {
        write(sent);
        write(closing());
    });
    wire::Received const received = call(server->address(), named("r1"));

    ASSERT_EQ(received.batches.size(), 2U);
    EngineResultBatch const& got = received.batches[0];
    EXPECT_EQ(got.requestId, "r1");
    EXPECT_FALSE(got.lastBatch);
    EXPECT_TRUE(got.status.ok());
    ASSERT_EQ(got.columns.size(), 2U);
    EXPECT_EQ(got.columns[0].name, "users.id");
    EXPECT_EQ(got.columns[0].type, EngineDataType::Integer);
    EXPECT_FALSE(got.columns[0].nullable);
    EXPECT_TRUE(got.columns[1].nullable);
    wire::expectRows(got.rows, sent.rows);
    EXPECT_TRUE(received.batches[1].lastBatch) << "the callback also gets the closing batch";
}

// The client reads into one message again and again. A field left over from
// the batch before would show up here.
TEST(EngineTransportStreamTest, ManyBatchesArriveInOrder)
{
    constexpr std::int64_t kCount = 200;
    auto server = startServer([](EngineRequest const&, EngineBatchWriter const& write) {
        for (std::int64_t n = 0; n < kCount; ++n) {
            write(numbered(n));
        }
        write(closing());
    });
    wire::Received const received = call(server->address(), named("r"));

    ASSERT_EQ(received.batches.size(), static_cast<std::size_t>(kCount) + 1);
    for (std::int64_t n = 0; n < kCount; ++n) {
        wire::expectRows(received.batches[static_cast<std::size_t>(n)].rows, { { wire::integer(n) } });
    }
    EXPECT_TRUE(received.batches.back().rows.empty());
}

// Streaming, not "collect, then send": the handler waits until the client has
// the first batch before it writes the second.
TEST(EngineTransportStreamTest, BatchArrivesWhileTheHandlerStillRuns)
{
    std::promise<void> firstArrived;
    std::future<void> arrived = firstArrived.get_future();
    std::atomic<bool> inTime { false };
    auto server = startServer([&](EngineRequest const&, EngineBatchWriter const& write) {
        write(numbered(1));
        inTime = arrived.wait_for(std::chrono::seconds(10)) == std::future_status::ready;
        write(closing());
    });

    auto client = EngineClientTransportFactory::createGrpc(server->address());
    int calls = 0;
    EngineStatus const status = client->executeStream(named("r"), [&](EngineResultBatch const&) {
        if (++calls == 1) {
            firstArrived.set_value();
        }
        return true;
    });
    EXPECT_TRUE(status.ok());
    EXPECT_EQ(calls, 2);
    EXPECT_TRUE(inTime);
}

TEST(EngineTransportStreamTest, EveryStatusCodeAndMessageArrives)
{
    std::vector<EngineStatusCode> const codes {
        EngineStatusCode::Ok,
        EngineStatusCode::InvalidArgument,
        EngineStatusCode::NotFound,
        EngineStatusCode::AlreadyExists,
        EngineStatusCode::TypeMismatch,
        EngineStatusCode::ResourceExhausted,
        EngineStatusCode::DeadlineExceeded,
        EngineStatusCode::Internal,
    };
    EngineStatus next;
    auto server = startServer([&next](EngineRequest const&, EngineBatchWriter const& write) { write(closing(next)); });

    for (EngineStatusCode const code : codes) {
        next.code = code;
        next.message = code == EngineStatusCode::Ok ? "" : "column 'x' does not exist";
        wire::Received const received = call(server->address(), named("r"));
        EXPECT_EQ(received.status.code, code);
        EXPECT_EQ(received.status.message, next.message);
        ASSERT_EQ(received.batches.size(), 1U);
        EXPECT_EQ(received.batches[0].status.code, code);
    }
}

// gRPC refuses messages over 4 MiB unless both sides raise the limit.
TEST(EngineTransportStreamTest, MessagesOverFourMebibytesPassBothWays)
{
    std::string const big(6U * 1024U * 1024U, 'x');
    EngineRequest request;
    EngineTable table;
    table.name = "t";
    table.rows = { { wire::text(big) } };
    request.tables = { table };

    auto server = startServer([](EngineRequest const& r, EngineBatchWriter const& write) {
        EngineResultBatch echo;
        echo.rows = r.tables.at(0).rows;
        write(echo);
        write(closing());
    });
    wire::Received const received = call(server->address(), request);
    ASSERT_EQ(received.batches.size(), 2U);
    EXPECT_TRUE(wire::same(received.batches[0].rows.at(0).at(0), wire::text(big)));
}

// ---------------------------------------------------------------------------
// Failures of the call
// ---------------------------------------------------------------------------

TEST(EngineTransportFailureTest, HandlerExceptionThrowsAtTheClientWithoutItsText)
{
    auto server = startServer([](EngineRequest const&, EngineBatchWriter const&) {
        throw std::runtime_error("salary 85000");
    });
    try {
        call(server->address(), named("r"));
        FAIL() << "expected std::runtime_error";
    } catch (std::runtime_error const& error) {
        std::string const what = error.what();
        EXPECT_NE(what.find("internal error"), std::string::npos) << what;
        EXPECT_EQ(what.find("85000"), std::string::npos) << "the exception's text may hold cell values";
    }
}

TEST(EngineTransportFailureTest, ExceptionThatIsNotStdExceptionIsCaughtToo)
{
    auto server = startServer([](EngineRequest const&, EngineBatchWriter const&) { throw 42; });
    try {
        call(server->address(), named("r"));
        FAIL() << "expected std::runtime_error";
    } catch (std::runtime_error const& error) {
        // gRPC has a safety net of its own, with another code and text.
        EXPECT_NE(std::string(error.what()).find("internal error"), std::string::npos) << error.what();
    }
}

TEST(EngineTransportFailureTest, ServerKeepsRunningAfterAHandlerException)
{
    auto server = startServer([](EngineRequest const& r, EngineBatchWriter const& write) {
        if (r.requestId == "bad") {
            throw std::runtime_error("boom");
        }
        write(closing());
    });
    EXPECT_THROW(call(server->address(), named("bad")), std::runtime_error);
    EXPECT_TRUE(call(server->address(), named("good")).status.ok());
}

TEST(EngineTransportFailureTest, NoHandlerFailsTheCall)
{
    auto server = EngineServerTransportFactory::createGrpc(kAnyPort);
    server->start();
    EXPECT_THROW(call(server->address(), named("r")), std::runtime_error);
}

TEST(EngineTransportFailureTest, StreamWithoutAClosingBatchThrows)
{
    auto server = startServer([](EngineRequest const&, EngineBatchWriter const& write) { write(numbered(1)); });
    EXPECT_THROW(call(server->address(), named("r")), std::runtime_error);
}

TEST(EngineTransportFailureTest, UnreachableServerThrowsOnTheCallNotOnCreation)
{
    auto server = startServer([](EngineRequest const&, EngineBatchWriter const& write) { write(closing()); });
    std::string const address = server->address();
    server->shutdown();

    std::unique_ptr<EngineClientTransport> client;
    ASSERT_NO_THROW(client = EngineClientTransportFactory::createGrpc(address));
    EXPECT_THROW(client->executeStream(named("r"), [](EngineResultBatch const&) { return true; }), std::runtime_error);
}

// ---------------------------------------------------------------------------
// Cancelling
// ---------------------------------------------------------------------------

TEST(EngineTransportCancelTest, CallbackReturningFalseCancelsBothSides)
{
    std::atomic<bool> writerSaidStop { false };
    auto server = startServer([&writerSaidStop](EngineRequest const&, EngineBatchWriter const& write) {
        auto const deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        std::int64_t n = 0;
        while (std::chrono::steady_clock::now() < deadline) {
            if (!write(numbered(n++))) {
                writerSaidStop = true;
                return;
            }
        }
    });

    auto client = EngineClientTransportFactory::createGrpc(server->address());
    int calls = 0;
    EngineStatus const status = client->executeStream(named("r"), [&calls](EngineResultBatch const&) {
        ++calls;
        return calls < 3;
    });
    EXPECT_EQ(status.code, EngineStatusCode::Cancelled);
    EXPECT_EQ(calls, 3) << "no callback after the one that said stop";

    server->shutdown(); // waits for the handler
    EXPECT_TRUE(writerSaidStop) << "the writer must return false once the client is gone";
}

TEST(EngineTransportCancelTest, ClientCanBeUsedAgainAfterCancelling)
{
    auto server = startServer([](EngineRequest const&, EngineBatchWriter const& write) {
        write(numbered(1));
        write(closing());
    });
    auto client = EngineClientTransportFactory::createGrpc(server->address());
    EXPECT_EQ(client->executeStream(named("a"), [](EngineResultBatch const&) { return false; }).code, EngineStatusCode::Cancelled);
    EXPECT_TRUE(client->executeStream(named("b"), [](EngineResultBatch const&) { return true; }).ok());
}

// ---------------------------------------------------------------------------
// Server lifecycle
// ---------------------------------------------------------------------------

TEST(EngineTransportServerTest, PortZeroIsReplacedByTheRealPort)
{
    auto server = EngineServerTransportFactory::createGrpc(kAnyPort);
    EXPECT_EQ(server->address(), kAnyPort);
    server->start();
    std::string const address = server->address();
    EXPECT_EQ(address.rfind("127.0.0.1:", 0), 0U) << address;
    EXPECT_NE(address, kAnyPort);
}

TEST(EngineTransportServerTest, StartOnAPortInUseThrows)
{
    auto first = startServer([](EngineRequest const&, EngineBatchWriter const&) {});
    auto second = EngineServerTransportFactory::createGrpc(first->address());
    EXPECT_THROW(second->start(), std::runtime_error);
}

TEST(EngineTransportServerTest, StartOnABadAddressThrows)
{
    auto server = EngineServerTransportFactory::createGrpc("not an address");
    EXPECT_THROW(server->start(), std::runtime_error);
}

TEST(EngineTransportServerTest, ShutdownBeforeStartAndTwiceIsFine)
{
    auto server = EngineServerTransportFactory::createGrpc(kAnyPort);
    server->shutdown();
    server->start();
    server->shutdown();
    server->shutdown();
}

TEST(EngineTransportServerTest, ShutdownFromAnotherThreadEndsWait)
{
    auto server = startServer([](EngineRequest const&, EngineBatchWriter const&) {});
    std::atomic<bool> returned { false };
    std::thread waiter([&] {
        server->wait();
        returned = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    EXPECT_FALSE(returned) << "wait() must block while the server runs";
    server->shutdown();
    waiter.join();
    EXPECT_TRUE(returned);
}

// Each handler waits for the other, so this only passes when both calls are
// being handled at the same time.
TEST(EngineTransportServerTest, TwoCallsAreHandledAtTheSameTime)
{
    std::mutex mutex;
    std::condition_variable changed;
    int inside = 0;
    std::atomic<int> met { 0 };
    auto server = startServer([&](EngineRequest const&, EngineBatchWriter const& write) {
        {
            std::unique_lock lock(mutex);
            ++inside;
            changed.notify_all();
            if (changed.wait_for(lock, std::chrono::seconds(10), [&] { return inside == 2; })) {
                ++met;
            }
        }
        write(closing());
    });

    std::string const address = server->address();
    auto other = std::async(std::launch::async, [&address] { return call(address, named("a")).status.ok(); });
    EXPECT_TRUE(call(address, named("b")).status.ok());
    EXPECT_TRUE(other.get());
    EXPECT_EQ(met, 2);
}
