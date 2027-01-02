#include "support/Check.h"
#include "support/ScriptedCatalogClient.h"

#include "hegadb/catalog/db-client/CatalogCache.h"

#include <array>
#include <atomic>
#include <string>

using hegadb::catalog::CatalogCache;
using hegadb::test::Disconnect;
using hegadb::test::Fail;
using hegadb::test::ScriptedCatalogClient;
using hegadb::test::waitUntil;
namespace transport = hegadb::transport;
using namespace std::chrono_literals;

namespace {

// A cache loaded with version 1, ready to subscribe to a scripted stream.
struct Subscriber {
    ScriptedCatalogClient client;
    CatalogCache cache { client };

    Subscriber() { cache.initialize(); }
};

transport::CatalogEvent snapshotEvent(std::uint64_t version, std::string table = "users")
{
    return { version, transport::CatalogSnapshotEvent { { { std::move(table), { } } } } };
}

transport::CatalogEvent createdEvent(std::uint64_t version, std::string table)
{
    return { version, transport::TableCreatedEvent { { std::move(table), { } } } };
}

transport::CatalogEvent droppedEvent(std::uint64_t version, std::string table)
{
    return { version, transport::TableDroppedEvent { std::move(table) } };
}

bool isAbout(std::chrono::milliseconds actual, std::chrono::seconds expected)
{
    constexpr auto early = 50ms;
    constexpr auto late = 900ms;
    return actual >= expected - early && actual < expected + late;
}

void testCreatedAndDropped()
{
    Subscriber s;
    s.cache.startSubscription();

    s.client.push(snapshotEvent(1));
    s.client.push(createdEvent(2, "orders"));
    CHECK(waitUntil([&] { return s.cache.catalog().version() == 2; }));
    CHECK(s.cache.catalog().findTable("orders") != nullptr);

    s.client.push(droppedEvent(3, "users"));
    CHECK(waitUntil([&] { return s.cache.catalog().version() == 3; }));
    CHECK(s.cache.catalog().findTable("users") == nullptr);
    CHECK(s.cache.catalog().findTable("orders") != nullptr);
}

void testVersionGapForcesReconnect()
{
    Subscriber s;
    s.cache.startSubscription();

    s.client.push(snapshotEvent(1));
    s.client.push(createdEvent(3, "skipped"));
    CHECK(waitUntil([&] { return s.client.calls() == 2; }));
    CHECK(s.client.rejected() == 1);
    CHECK(s.cache.catalog().version() == 1);
    CHECK(s.cache.catalog().findTable("skipped") == nullptr);

    // A new stream must begin with a snapshot, even if the delta looks next.
    s.client.push(createdEvent(2, "early"));
    CHECK(waitUntil([&] { return s.client.calls() == 3; }));
    CHECK(s.client.rejected() == 2);
    CHECK(s.cache.catalog().findTable("early") == nullptr);

    s.client.push(snapshotEvent(3, "recovered"));
    CHECK(waitUntil([&] { return s.cache.catalog().version() == 3; }));
    CHECK(s.cache.catalog().findTable("recovered") != nullptr);
}

void testDelayResetsAfterAnEvent()
{
    std::atomic<int> errors = 0;
    Subscriber s;
    s.cache.startSubscription([&](std::string const&) { ++errors; });

    s.client.push(Fail { });
    s.client.push(Disconnect { });
    s.client.push(snapshotEvent(1));
    s.client.push(Disconnect { });
    CHECK(waitUntil([&] { return s.client.calls() == 4; }));

    CHECK(isAbout(s.client.delayAfterCall(0), 1s));
    CHECK(isAbout(s.client.delayAfterCall(1), 2s));
    CHECK(isAbout(s.client.delayAfterCall(2), 1s));
    CHECK(errors == 1);
}

// Takes about a minute: the sum of the delays below.
void testDelayDoublesUpToCap()
{
    constexpr std::array delays { 1s, 2s, 4s, 8s, 16s, 30s };
    Subscriber s;
    for (std::size_t i = 0; i < delays.size(); ++i)
        s.client.push(Disconnect { });
    s.cache.startSubscription();

    CHECK(waitUntil([&] { return s.client.calls() == delays.size() + 1; }, 90s));
    for (std::size_t i = 0; i < delays.size(); ++i) {
        CHECK(isAbout(s.client.delayAfterCall(i), delays[i]));
    }
}

bool stopsQuickly(CatalogCache& cache)
{
    auto const start = ScriptedCatalogClient::Clock::now();
    cache.stopSubscription();
    return ScriptedCatalogClient::Clock::now() - start < 500ms;
}

void testStopWhileStreaming()
{
    Subscriber s;
    s.cache.startSubscription();
    CHECK(waitUntil([&] { return s.client.calls() == 1; }));
    CHECK(stopsQuickly(s.cache));
}

void testStopWhileWaitingToRetry()
{
    Subscriber s;
    s.cache.startSubscription();
    CHECK(waitUntil([&] { return s.client.calls() == 1; }));
    s.client.push(Disconnect { });
    std::this_thread::sleep_for(200ms);
    CHECK(stopsQuickly(s.cache));
    CHECK(s.client.calls() == 1);
}

void testRepeatedStopAndDestruction()
{
    Subscriber s;
    s.cache.startSubscription();
    s.cache.stopSubscription();
    s.cache.stopSubscription();
    s.cache.startSubscription(); // The destructor must stop this one.
}

}

int main()
{
    testCreatedAndDropped();
    testVersionGapForcesReconnect();
    testDelayResetsAfterAnEvent();
    testDelayDoublesUpToCap();
    testStopWhileStreaming();
    testStopWhileWaitingToRetry();
    testRepeatedStopAndDestruction();
    std::cout << "All subscription tests passed.\n";
}
