// Plan step 11: what the service logs, and what it must never log.
//
// THE REDACTION TESTS IN THIS FILE GUARD EVERY LATER CHANGE. If one fails,
// something writes request contents to the log. Fix that, not the test.
//
// Contract: docs/interface.md, "Logging".

#include <hegadb/plaintext_query_engine/RequestContext.h>
#include <hegadb/plaintext_query_engine/service/EngineService.h>
#include <hegadb/plaintext_query_engine/service/LogEvents.h>
#include <hegadb/plaintext_query_engine/service/ScopedTimer.h>
#include <hegadb/transport/EngineClientTransport.h>
#include <hegadb/transport/EngineClientTransportFactory.h>
#include <hegadb/transport/EngineServerTransport.h>
#include <hegadb/transport/EngineServerTransportFactory.h>

#include "fixtures.h"
#include "log_capture.h"
#include "service_helpers.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <regex>
#include <set>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using namespace hegadb::plaintext;
using namespace hegadb::transport;
using testing_support::LogCapture;

// One sentinel per kind of data. None may appear in any log line.
std::string const kSecret = "ZZ_SECRET_42";
constexpr std::int64_t kSecretInteger = 7319735197351;
constexpr double kSecretFloat = 86420.13579;
std::vector<std::string> const kSentinels { kSecret, "7319735197351", "86420.13579", "86420.1" };

static_assert(!std::is_copy_constructible_v<service::ScopedTimer>);
static_assert(!std::is_copy_assignable_v<service::ScopedTimer>);
static_assert(!std::is_move_constructible_v<service::ScopedTimer>, "a moved-from timer would log a second line");
static_assert(!std::is_convertible_v<RequestContext, service::ScopedTimer>, "the constructor must be explicit");
static_assert(std::is_nothrow_destructible_v<service::ScopedTimer>);

EngineTable patients()
{
    EngineTable table;
    table.name = "patients";
    table.columns = {
        wire::column("id", EngineDataType::Integer, false),
        wire::column("name", EngineDataType::String),
        wire::column("cost", EngineDataType::Float),
    };
    table.rows = {
        { wire::integer(kSecretInteger), wire::text(kSecret), wire::real(kSecretFloat) },
        { wire::integer(2), wire::null(), wire::real(1.5) },
    };
    return table;
}

EngineTable visits()
{
    EngineTable table;
    table.name = "visits";
    table.columns = { wire::column("patient", EngineDataType::Integer), wire::column("note", EngineDataType::String) };
    table.rows = { { wire::integer(kSecretInteger), wire::text(kSecret) } };
    return table;
}

EngineRequest requestFor(std::vector<EngineTable> tables)
{
    EngineRequest request;
    request.requestId = "r1";
    request.tables = std::move(tables);
    return request;
}

bool writeOk(EngineResultBatch const&)
{
    return true;
}

// Runs the handler in this thread and returns the lines it logged. The timer's
// duration is replaced by "T", so lines can be compared as text.
std::vector<std::string> linesOf(EngineRequest const& request, EngineBatchWriter const& write = writeOk, service::Limits const& limits = {})
{
    LogCapture capture;
    try {
        service::makeRequestHandler(limits)(request, write);
    } catch (...) {
        // Some tests make the writer throw. The transport would catch it.
    }
    capture.finish();

    std::vector<std::string> lines = capture.lines();
    for (std::string& line : lines) {
        line = std::regex_replace(line, std::regex("duration_ms=[0-9]+\\.[0-9]{3}$"), "duration_ms=T");
    }
    return lines;
}

using Lines = std::vector<std::string>;
std::string const kTimerLine = "[info] request=r1 event=timer duration_ms=T";

void expectNoSentinel(std::string const& log)
{
    for (std::string const& sentinel : kSentinels) {
        EXPECT_EQ(log.find(sentinel), std::string::npos) << "'" << sentinel << "' was logged:\n"
                                                         << log;
    }
}

} // namespace

// ---------------------------------------------------------------------------
// The lines of each kind of request
// ---------------------------------------------------------------------------

TEST(LogEventsTest, SuccessfulRequest)
{
    EXPECT_EQ(linesOf(requestFor({ patients() })),
        (Lines {
            "[info] request=r1 event=received tables=1 rows_in=2",
            "[debug] request=r1 event=planned",
            "[info] request=r1 event=finished status=Ok rows_out=2 batches=1",
            kTimerLine,
        }));
}

TEST(LogEventsTest, CountsRowsOfAllTablesAndEveryDataBatch)
{
    EngineRequest request = requestFor({ wire::table(fixtures::usersTable()), wire::table(fixtures::ordersTable()) });
    request.join = wire::join("users", "id", "orders", "user_id");
    service::Limits limits;
    limits.batchSize = 2;

    std::size_t dataBatches = 0;
    Lines const lines = linesOf(request, [&dataBatches](EngineResultBatch const& batch) {
        dataBatches += batch.lastBatch ? 0 : 1;
        return true; }, limits);
    ASSERT_EQ(lines.size(), 4U);
    EXPECT_EQ(lines[0], "[info] request=r1 event=received tables=2 rows_in=10");
    EXPECT_GT(dataBatches, 1U);
    EXPECT_EQ(lines[2], "[info] request=r1 event=finished status=Ok rows_out=5 batches=" + std::to_string(dataBatches));
}

TEST(LogEventsTest, RequestTheMapperRejects)
{
    EXPECT_EQ(linesOf(requestFor({ patients(), patients() })),
        (Lines {
            "[info] request=r1 event=received tables=2 rows_in=4",
            "[warning] request=r1 event=failed status=AlreadyExists rows_out=0 batches=0",
            kTimerLine,
        }));
}

// "planned" promises a valid plan, so an invalid one must not log it.
TEST(LogEventsTest, InvalidPlanIsNotLoggedAsPlanned)
{
    EngineRequest request = requestFor({ patients() });
    request.projection = { "email" };
    EXPECT_EQ(linesOf(request),
        (Lines {
            "[info] request=r1 event=received tables=1 rows_in=2",
            "[warning] request=r1 event=failed status=NotFound rows_out=0 batches=0",
            kTimerLine,
        }));
}

TEST(LogEventsTest, ClientThatGoesAwayIsCancelledNotFailed)
{
    service::Limits limits;
    limits.batchSize = 1;
    int writes = 0;
    Lines const lines = linesOf(requestFor({ patients() }), [&writes](EngineResultBatch const&) { return ++writes < 2; }, limits);
    EXPECT_EQ(lines,
        (Lines {
            "[info] request=r1 event=received tables=1 rows_in=2",
            "[debug] request=r1 event=planned",
            "[info] request=r1 event=cancelled rows_out=1 batches=1",
            kTimerLine,
        }));
}

TEST(LogEventsTest, ExceptionIsLoggedAsInternalAndTimed)
{
    Lines const lines = linesOf(requestFor({ patients() }), [](EngineResultBatch const&) -> bool { throw std::runtime_error(kSecret); });
    EXPECT_EQ(lines,
        (Lines {
            "[info] request=r1 event=received tables=1 rows_in=2",
            "[debug] request=r1 event=planned",
            "[warning] request=r1 event=failed status=Internal rows_out=0 batches=0",
            kTimerLine,
        }));
}

TEST(LogEventsTest, ClientGoneAtTheClosingBatchIsCancelled)
{
    Lines const lines = linesOf(requestFor({ patients() }), [](EngineResultBatch const& batch) { return !batch.lastBatch; });
    ASSERT_EQ(lines.size(), 4U);
    EXPECT_EQ(lines[2], "[info] request=r1 event=cancelled rows_out=2 batches=1");
}

// Reporting a failure can fail as well. That is still one request and one
// "failed" line.
TEST(LogEventsTest, ExceptionWhileReportingAFailureLogsFailedOnce)
{
    Lines const lines = linesOf(requestFor({ patients(), patients() }), [](EngineResultBatch const&) -> bool { throw std::runtime_error("boom"); });
    EXPECT_EQ(lines,
        (Lines {
            "[info] request=r1 event=received tables=2 rows_in=4",
            "[warning] request=r1 event=failed status=Internal rows_out=0 batches=0",
            kTimerLine,
        }));
}

TEST(LogEventsTest, ExceptionStillReachesTheTransport)
{
    LogCapture capture;
    EXPECT_THROW(service::makeRequestHandler(service::Limits {})(requestFor({ patients() }),
                     [](EngineResultBatch const&) -> bool { throw std::runtime_error("boom"); }),
        std::runtime_error);
}

// ---------------------------------------------------------------------------
// The request ID
// ---------------------------------------------------------------------------

TEST(LogRequestIdTest, LineBreakInTheIdCantForgeALine)
{
    EngineRequest request = requestFor({ patients() });
    request.requestId = "r1\n[info] request=r2 event=finished status=Ok";
    std::vector<std::string> const lines = linesOf(request);
    ASSERT_EQ(lines.size(), 4U);
    for (std::string const& line : lines) {
        EXPECT_NE(line.find("request=<invalid> "), std::string::npos) << line;
    }
}

TEST(LogRequestIdTest, ClientStillGetsItsOwnIdBack)
{
    EngineRequest request = requestFor({ patients() });
    request.requestId = "not loggable!";
    linesOf(request, [](EngineResultBatch const& batch) {
        EXPECT_EQ(batch.requestId, "not loggable!");
        return true;
    });
}

// ---------------------------------------------------------------------------
// The timer
// ---------------------------------------------------------------------------

namespace {

double loggedDuration(LogCapture const& capture)
{
    std::smatch match;
    std::string const log = capture.everything();
    if (!std::regex_search(log, match, std::regex("duration_ms=([0-9]+\\.[0-9]{3})"))) {
        ADD_FAILURE() << "no duration in: " << log;
        return -1;
    }
    return std::stod(match[1].str());
}

} // namespace

TEST(ScopedTimerTest, LogsOnceAtTheEndOfTheScope)
{
    LogCapture capture;
    {
        service::ScopedTimer const timer(makeRequestContext("r1", 1));
        EXPECT_TRUE(capture.lines().empty()) << "nothing before the scope ends";
    }
    capture.finish();
    ASSERT_EQ(capture.lines().size(), 1U);
}

// Also shows that the timer keeps copies: the context is a temporary.
TEST(ScopedTimerTest, MeasuresFromTheContextsStartInMilliseconds)
{
    LogCapture capture;
    {
        RequestContext context = makeRequestContext("r1", 1);
        context.start -= std::chrono::milliseconds(5000);
        service::ScopedTimer const timer(context);
    }
    capture.finish();
    double const duration = loggedDuration(capture);
    EXPECT_GE(duration, 5000.0);
    EXPECT_LT(duration, 15000.0);
}

TEST(ScopedTimerTest, LogsWhenAnExceptionLeavesTheScope)
{
    LogCapture capture;
    try {
        service::ScopedTimer const timer(makeRequestContext("r1", 1));
        throw std::runtime_error("boom");
    } catch (std::runtime_error const&) {
    }
    capture.finish();
    EXPECT_EQ(capture.lines().size(), 1U);
}

// ---------------------------------------------------------------------------
// Redaction
// ---------------------------------------------------------------------------

// If this one fails, the others prove nothing.
TEST(RedactionTest, TheCaptureWouldNoticeALeak)
{
    LogCapture capture;
    spdlog::trace("cell {}", kSecret);
    std::fputs("on stderr 7319735197351\n", stderr);
    std::fputs("on stdout 86420.13579\n", stdout);
    capture.finish();
    std::string const log = capture.everything();
    EXPECT_NE(log.find(kSecret), std::string::npos);
    EXPECT_NE(log.find("7319735197351"), std::string::npos);
    EXPECT_NE(log.find("86420.13579"), std::string::npos);
}

namespace {

struct Scenario {
    std::string name;
    std::function<void(EngineRequest&)> change;
    bool succeeds;
};

std::vector<Scenario> scenarios()
{
    return {
        { "plain table", [](EngineRequest&) {}, true },
        { "join on a secret key", [](EngineRequest& r) {
             r.tables.push_back(visits());
             r.join = wire::join("patients", "id", "visits", "patient"); }, true },
        { "mask", [](EngineRequest& r) { r.masks = { wire::mask("patients", { 1, 0 }) }; }, true },
        { "secret in a projected name", [](EngineRequest& r) { r.projection = { kSecret }; }, false },
        { "secret as a table name", [](EngineRequest& r) { r.tables.push_back(r.tables[0]); r.tables[1].name = kSecret; }, false },
        { "secret table twice", [](EngineRequest& r) { r.tables[0].name = kSecret; r.tables.push_back(r.tables[0]); }, false },
        { "secret column twice", [](EngineRequest& r) { r.tables[0].columns[0].name = kSecret; r.tables[0].columns[1].name = kSecret; }, false },
        { "secret column without a type", [](EngineRequest& r) { r.tables[0].columns[0] = wire::column(kSecret, EngineDataType::Unspecified); }, false },
        { "text in an integer column", [](EngineRequest& r) { r.tables[0].rows[0][0] = wire::text(kSecret); }, false },
        { "integer in a text column", [](EngineRequest& r) { r.tables[0].rows[0][1] = wire::integer(kSecretInteger); }, false },
        { "NULL in a NOT NULL column", [](EngineRequest& r) { r.tables[0].rows[1][0] = wire::null(); }, false },
        { "row too short", [](EngineRequest& r) { r.tables[0].rows[0].pop_back(); }, false },
        { "mask for a secret table", [](EngineRequest& r) { r.masks = { wire::mask(kSecret, { 1, 1 }) }; }, false },
        { "mask too short", [](EngineRequest& r) { r.masks = { wire::mask("patients", { 1 }) }; }, false },
        { "join with a secret column", [](EngineRequest& r) {
             r.tables.push_back(visits());
             r.join = wire::join("patients", kSecret, "visits", "patient"); }, false },
        { "secret in the request ID, with a space", [](EngineRequest& r) { r.requestId = "patient " + kSecret; }, true },
        { "text that is not UTF-8", [](EngineRequest& r) { r.tables[0].rows[0][1] = wire::text(kSecret + "\xFF"); }, true },
    };
}

} // namespace

// Through gRPC, so the transport's own output is checked too.
TEST(RedactionTest, NoSentinelInAnyLogOfAnyRequest)
{
    for (Scenario const& scenario : scenarios()) {
        SCOPED_TRACE(scenario.name);
        EngineRequest request = requestFor({ patients() });
        scenario.change(request);

        LogCapture capture;
        auto server = EngineServerTransportFactory::createGrpc("127.0.0.1:0");
        server->setRequestHandler(service::makeRequestHandler(service::Limits {}));
        server->start();
        EngineStatus const status = EngineClientTransportFactory::createGrpc(server->address())->executeStream(request, writeOk);
        server->shutdown();
        capture.finish();

        EXPECT_EQ(status.ok(), scenario.succeeds) << status.message;
        EXPECT_GE(capture.lines().size(), 3U) << "a silent service would pass for the wrong reason";
        expectNoSentinel(capture.everything());
    }
}

TEST(RedactionTest, NoSentinelWhenTheClientStopsOrTheWriterThrows)
{
    std::vector<EngineBatchWriter> const writers {
        [](EngineResultBatch const&) { return false; },
        [](EngineResultBatch const&) -> bool { throw std::runtime_error(kSecret); },
        [](EngineResultBatch const&) -> bool { throw kSecret; },
    };
    for (EngineBatchWriter const& writer : writers) {
        LogCapture capture;
        try {
            service::makeRequestHandler(service::Limits {})(requestFor({ patients() }), writer);
        } catch (...) {
        }
        capture.finish();
        EXPECT_GE(capture.lines().size(), 3U);
        expectNoSentinel(capture.everything());
    }
}

// The log has only the code. The client must still learn what was wrong.
TEST(RedactionTest, ClientStillGetsTheFullMessage)
{
    EngineRequest request = requestFor({ patients() });
    request.projection = { "email" };
    std::string message;
    linesOf(request, [&message](EngineResultBatch const& batch) {
        message = batch.status.message;
        return true;
    });
    EXPECT_NE(message.find("email"), std::string::npos) << message;
}

// Reads the source code: a new log call in any other file fails here, even if
// no request above happens to reach it.
TEST(RedactionTest, OnlyThreeFilesMayWriteLogs)
{
    namespace fs = std::filesystem;
    fs::path const root { HEGADB_SOURCE_DIR };
    std::set<std::string> const allowed { "main.cpp", "LogEvents.cpp", "ScopedTimer.cpp" };
    std::regex const writesLogs(R"(logging::|spdlog|Logger\.h|std::(cout|cerr|clog)|printf|fputs|\bputs\b|syslog)");

    std::vector<fs::path> files;
    for (char const* directory : { "plaintext_query_engine/src", "plaintext_query_engine/include", "plaintext_query_engine/service", "transport" }) {
        for (fs::directory_entry const& entry : fs::recursive_directory_iterator(root / directory)) {
            std::string const extension = entry.path().extension().string();
            bool const isTransport = std::string(directory) == "transport";
            bool const isEngine = entry.path().filename().string().find("Engine") != std::string::npos;
            if ((extension == ".cpp" || extension == ".h") && (!isTransport || isEngine)) {
                files.push_back(entry.path());
            }
        }
    }
    ASSERT_GT(files.size(), 40U) << "the scan didn't find the sources";

    for (fs::path const& file : files) {
        bool const inService = file.string().find("plaintext_query_engine/service/") != std::string::npos;
        if (inService && allowed.contains(file.filename().string())) {
            continue;
        }
        std::ifstream input(file);
        std::size_t number = 0;
        for (std::string line; std::getline(input, line);) {
            ++number;
            EXPECT_FALSE(std::regex_search(line, writesLogs)) << file.string() << ":" << number << ": " << line;
        }
    }
}
