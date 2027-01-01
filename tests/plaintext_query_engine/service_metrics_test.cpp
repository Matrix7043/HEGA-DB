// Plan step 13: what the service reports about itself. The handler's metrics,
// the GetMetrics call and gRPC's health service.
//
// Contract: docs/interface.md, "Monitoring".

#include <hegadb/plaintext_query_engine/service/Config.h>
#include <hegadb/plaintext_query_engine/service/EngineService.h>
#include <hegadb/transport/EngineClientTransport.h>
#include <hegadb/transport/EngineClientTransportFactory.h>
#include <hegadb/transport/EngineServerTransport.h>
#include <hegadb/transport/EngineServerTransportFactory.h>

#include "fixtures.h"
#include "metrics_text.h"
#include "service_helpers.h"

#include <grpcpp/generic/generic_stub.h>
#include <grpcpp/grpcpp.h>
#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace hegadb::plaintext;
using namespace hegadb::transport;
using namespace std::chrono_literals;
using service::EngineResources;
using testing_support::MetricsText;
using testing_support::parseMetrics;

constexpr char const* kAnyPort = "127.0.0.1:0";
constexpr char const* kServiceName = "hegadb.transport.grpc.PlaintextQueryEngine";

EngineRequest peopleRequest()
{
    EngineRequest request;
    request.requestId = "r1";
    request.tables = { wire::table(fixtures::peopleTable()) };
    return request;
}

EngineRequest unknownColumnRequest()
{
    EngineRequest request = peopleRequest();
    request.projection = { "no_such_column" };
    return request;
}

double peopleRows()
{
    return static_cast<double>(fixtures::peopleTable().rowCount());
}

struct Service {
    explicit Service(Limits const& limits = { })
        : resources(std::make_shared<EngineResources>(limits))
        , handler(service::makeRequestHandler(limits, resources))
    {
    }

    void run(EngineRequest const& request) const
    {
        handler(request, [](EngineResultBatch const&) { return true; });
    }

    MetricsText metrics() const
    {
        return parseMetrics(resources->metrics.render(resources->memory.bytesInUse()));
    }

    std::shared_ptr<EngineResources> resources;
    EngineServerTransport::RequestHandler handler;
};

double totalErrors(MetricsText const& text)
{
    double total = 0;
    for (auto const& [series, value] : text.samples) {
        if (series.starts_with("hegadb_engine_errors_total")) {
            total += value;
        }
    }
    return total;
}

struct RawAnswer {
    ::grpc::StatusCode code;
    std::string answer;
};

// Calls any gRPC method with a message that is already bytes.
RawAnswer callRaw(std::string const& address, std::string const& method, std::string const& message)
{
    ::grpc::Slice const slice(message);
    ::grpc::ByteBuffer const request(&slice, 1);

    ::grpc::GenericStub stub(::grpc::CreateChannel(address, ::grpc::InsecureChannelCredentials()));
    ::grpc::ClientContext context;
    context.set_deadline(std::chrono::system_clock::now() + 10s);
    ::grpc::CompletionQueue queue;
    auto const call = stub.PrepareUnaryCall(&context, method, request, &queue);
    call->StartCall();

    ::grpc::ByteBuffer response;
    ::grpc::Status status;
    call->Finish(&response, &status, nullptr);
    void* tag = nullptr;
    bool ok = false;
    queue.Next(&tag, &ok);

    RawAnswer result { status.error_code(), "" };
    std::vector<::grpc::Slice> slices;
    if (status.ok() && response.Dump(&slices).ok()) {
        for (::grpc::Slice const& part : slices) {
            result.answer.append(reinterpret_cast<char const*>(part.begin()), part.size());
        }
    }
    return result;
}

// One health check, as grpc_health_probe does it. The standard messages are
// tiny, so they are written by hand here: request field 1 is the service
// name, response field 1 is the state, and 1 means SERVING.
std::string const kServing { "\x08\x01" };

RawAnswer checkHealth(std::string const& address, std::string const& serviceName)
{
    std::string message;
    if (!serviceName.empty()) {
        message = std::string("\x0a") + static_cast<char>(serviceName.size()) + serviceName;
    }
    return callRaw(address, "/grpc.health.v1.Health/Check", message);
}

std::unique_ptr<EngineServerTransport> startServer(Service const& service)
{
    auto server = EngineServerTransportFactory::createGrpc(kAnyPort);
    server->setRequestHandler(service.handler);
    server->setMetricsProvider([resources = service.resources] {
        return resources->metrics.render(resources->memory.bytesInUse());
    });
    server->start();
    return server;
}

} // namespace

// ---------------------------------------------------------------------------
// The handler
// ---------------------------------------------------------------------------

TEST(ServiceMetricsTest, CountersIncreaseAsQueriesRun)
{
    Limits limits;
    limits.batchSize = 2;
    Service const service(limits);
    double const batches = static_cast<double>((fixtures::peopleTable().rowCount() + 1) / 2);

    for (int n = 1; n <= 3; ++n) {
        service.run(peopleRequest());
        MetricsText const text = service.metrics();
        EXPECT_EQ(text.at("hegadb_engine_queries_total"), n);
        EXPECT_EQ(text.at("hegadb_engine_rows_in_total"), n * peopleRows());
        EXPECT_EQ(text.at("hegadb_engine_rows_out_total"), n * peopleRows());
        EXPECT_EQ(text.at("hegadb_engine_batches_sent_total"), n * batches) << "the closing batch doesn't count";
        EXPECT_EQ(text.at("hegadb_engine_query_duration_seconds_count"), n);
        EXPECT_EQ(totalErrors(text), 0);
    }
}

TEST(ServiceMetricsTest, FailedQueryCountsOnceUnderItsCode)
{
    Service const service;
    service.run(unknownColumnRequest());
    MetricsText const text = service.metrics();
    EXPECT_EQ(text.at("hegadb_engine_queries_total"), 1);
    EXPECT_EQ(text.errors("NotFound"), 1);
    EXPECT_EQ(totalErrors(text), 1);
    EXPECT_EQ(text.at("hegadb_engine_query_duration_seconds_count"), 1);
    EXPECT_EQ(text.at("hegadb_engine_rows_out_total"), 0);
}

TEST(ServiceMetricsTest, RefusedQueryCountsToo)
{
    Limits limits;
    limits.maxInputRows = 1;
    Service const service(limits);
    service.run(peopleRequest());
    MetricsText const text = service.metrics();
    EXPECT_EQ(text.at("hegadb_engine_queries_total"), 1);
    EXPECT_EQ(text.errors("ResourceExhausted"), 1);
    EXPECT_EQ(totalErrors(text), 1);
}

TEST(ServiceMetricsTest, ExceptionCountsOnceAsInternal)
{
    Service const service;
    EXPECT_THROW(service.handler(peopleRequest(), [](EngineResultBatch const&) -> bool { throw std::runtime_error("x"); }),
        std::runtime_error);
    MetricsText const text = service.metrics();
    EXPECT_EQ(text.errors("Internal"), 1);
    EXPECT_EQ(totalErrors(text), 1);
    EXPECT_EQ(text.at("hegadb_engine_query_duration_seconds_count"), 1);
}

TEST(ServiceMetricsTest, ClientThatLeavesIsNoError)
{
    Service const service;
    service.handler(peopleRequest(), [](EngineResultBatch const&) { return false; });
    MetricsText const text = service.metrics();
    EXPECT_EQ(text.at("hegadb_engine_queries_total"), 1);
    EXPECT_EQ(totalErrors(text), 0);
    EXPECT_EQ(text.at("hegadb_engine_batches_sent_total"), 0) << "a batch nobody received wasn't sent";
    EXPECT_EQ(text.at("hegadb_engine_query_duration_seconds_count"), 1);
}

TEST(ServiceMetricsTest, MemoryGaugeWhileAQueryRuns)
{
    Service const service;
    double during = 0;
    service.handler(peopleRequest(), [&](EngineResultBatch const&) {
        during = service.metrics().at("hegadb_engine_memory_bytes_in_use");
        return true;
    });
    EXPECT_GT(during, 0);
    EXPECT_EQ(service.metrics().at("hegadb_engine_memory_bytes_in_use"), 0);
}

TEST(ServiceMetricsTest, SlowQueryFillsTheRightBuckets)
{
    Service const service;
    bool slept = false;
    service.handler(peopleRequest(), [&slept](EngineResultBatch const&) {
        if (!slept) {
            std::this_thread::sleep_for(25ms);
            slept = true;
        }
        return true;
    });
    MetricsText const text = service.metrics();
    EXPECT_EQ(text.bucket("0.02"), 0);
    EXPECT_EQ(text.bucket("+Inf"), 1);
    EXPECT_GE(text.at("hegadb_engine_query_duration_seconds_sum"), 0.025);
}

// Without gRPC on purpose: see tsan_suppressions.cpp.
TEST(ServiceMetricsTest, ManyThreadsWhileMetricsAreRead)
{
    constexpr int kThreads = 4; // fewer than maxConcurrentQueries
    constexpr int kRounds = 50;
    Service const service;
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([&service] {
            for (int i = 0; i < kRounds; ++i) {
                service.run(peopleRequest());
                service.run(unknownColumnRequest());
            }
        });
    }
    for (int i = 0; i < 50; ++i) {
        static_cast<void>(service.metrics());
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    double const each = kThreads * kRounds;
    MetricsText const text = service.metrics();
    EXPECT_EQ(text.at("hegadb_engine_queries_total"), 2 * each);
    EXPECT_EQ(text.at("hegadb_engine_rows_out_total"), each * peopleRows());
    EXPECT_EQ(text.errors("NotFound"), each);
    EXPECT_EQ(text.at("hegadb_engine_query_duration_seconds_count"), 2 * each);
}

// ---------------------------------------------------------------------------
// GetMetrics
// ---------------------------------------------------------------------------

TEST(GetMetricsTest, ReportsQueriesThatRanThroughGrpc)
{
    Service const service;
    auto const server = startServer(service);
    auto const client = EngineClientTransportFactory::createGrpc(server->address());
    EXPECT_EQ(parseMetrics(client->metrics()).at("hegadb_engine_queries_total"), 0);

    auto const ignore = [](EngineResultBatch const&) { return true; };
    EXPECT_TRUE(client->executeStream(peopleRequest(), ignore).ok());
    EXPECT_FALSE(client->executeStream(unknownColumnRequest(), ignore).ok());

    MetricsText const text = parseMetrics(client->metrics());
    EXPECT_EQ(text.at("hegadb_engine_queries_total"), 2) << "asking for metrics is not a query";
    EXPECT_EQ(text.at("hegadb_engine_rows_out_total"), peopleRows());
    EXPECT_EQ(text.errors("NotFound"), 1);
    EXPECT_EQ(text.at("hegadb_engine_query_duration_seconds_count"), 2);
}

TEST(GetMetricsTest, NothingFromTheRequestAppears)
{
    Service const service;
    auto const server = startServer(service);
    auto const client = EngineClientTransportFactory::createGrpc(server->address());

    EngineRequest request;
    request.requestId = "SECRET-id";
    EngineTable table;
    table.name = "SECRET_table";
    table.columns = { wire::column("SECRET_column", EngineDataType::String) };
    table.rows = { { wire::text("SECRET value") } };
    request.tables = { table };
    auto const ignore = [](EngineResultBatch const&) { return true; };
    EXPECT_TRUE(client->executeStream(request, ignore).ok());
    request.projection = { "SECRET_other" };
    EXPECT_FALSE(client->executeStream(request, ignore).ok());

    EXPECT_EQ(client->metrics().find("SECRET"), std::string::npos);
}

TEST(GetMetricsTest, WithoutAProviderTheCallFails)
{
    auto const server = EngineServerTransportFactory::createGrpc(kAnyPort);
    server->start();
    auto const client = EngineClientTransportFactory::createGrpc(server->address());
    EXPECT_THROW(static_cast<void>(client->metrics()), std::runtime_error);

    std::string const method = std::string("/") + kServiceName + "/GetMetrics";
    EXPECT_EQ(callRaw(server->address(), method, "").code, ::grpc::StatusCode::FAILED_PRECONDITION);
}

TEST(GetMetricsTest, ThrowingProviderFailsWithoutItsText)
{
    auto const server = EngineServerTransportFactory::createGrpc(kAnyPort);
    server->setMetricsProvider([]() -> std::string { throw std::runtime_error("SECRET"); });
    server->start();
    auto const client = EngineClientTransportFactory::createGrpc(server->address());
    for (int i = 0; i < 2; ++i) { // the server survives the first one
        try {
            static_cast<void>(client->metrics());
            ADD_FAILURE() << "should have thrown";
        } catch (std::runtime_error const& error) {
            std::string const message = error.what();
            EXPECT_EQ(message.find("SECRET"), std::string::npos) << message;
            EXPECT_NE(message.find("internal error"), std::string::npos) << message;
        }
    }
}

// ---------------------------------------------------------------------------
// Health
// ---------------------------------------------------------------------------

TEST(HealthTest, ServingAfterStartUp)
{
    Service const service;
    auto const server = startServer(service);

    RawAnswer const whole = checkHealth(server->address(), "");
    EXPECT_EQ(whole.code, ::grpc::StatusCode::OK);
    EXPECT_EQ(whole.answer, kServing);

    RawAnswer const engine = checkHealth(server->address(), kServiceName);
    EXPECT_EQ(engine.code, ::grpc::StatusCode::OK);
    EXPECT_EQ(engine.answer, kServing);
}

TEST(HealthTest, UnknownServiceIsNotFound)
{
    Service const service;
    auto const server = startServer(service);
    EXPECT_EQ(checkHealth(server->address(), "no.such.Service").code, ::grpc::StatusCode::NOT_FOUND);
}

TEST(HealthTest, NoAnswerAfterShutdown)
{
    Service const service;
    auto const server = startServer(service);
    server->shutdown();
    EXPECT_NE(checkHealth(server->address(), "").code, ::grpc::StatusCode::OK);
}

// Health and metrics matter most when the service is busy.
TEST(HealthTest, AnswersWhileEveryPlaceIsTaken)
{
    Limits limits;
    limits.maxConcurrentQueries = 1;
    Service const service(limits);
    auto const server = startServer(service);
    auto const pass = service.resources->gate.enter();
    ASSERT_TRUE(pass.ok());

    EXPECT_EQ(checkHealth(server->address(), "").answer, kServing);
    auto const client = EngineClientTransportFactory::createGrpc(server->address());
    EXPECT_NO_THROW(static_cast<void>(parseMetrics(client->metrics())));
}
