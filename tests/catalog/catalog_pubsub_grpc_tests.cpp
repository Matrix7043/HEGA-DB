#include "support/QueriesDuringUpdates.h"
#include "support/TestCatalogServer.h"

#include "hegadb/transport/grpc/GrpcCatalogClient.h"

#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <unistd.h>
#include <vector>

using hegadb::catalog::CatalogCache;
using hegadb::test::idTable;
using hegadb::test::TestCatalogServer;
using hegadb::test::waitUntil;
using hegadb::transport::grpc::GrpcCatalogClient;
namespace transport = hegadb::transport;
namespace fs = std::filesystem;

namespace {

// Derived from the process id so parallel runs rarely collide.
std::string const address = "127.0.0.1:" + std::to_string(20000 + getpid() % 20000);

// Subscribes on its own thread and keeps every event received.
class EventRecorder {
public:
    explicit EventRecorder(transport::CatalogClientTransport& client)
        : subscriber_([this, &client](std::stop_token stop) {
            client.subscribe([this](transport::CatalogEvent const& event) { return record(event); }, stop);
        })
    {
    }

    bool waitForCount(std::size_t count) const
    {
        return waitUntil([&] { return events().size() == count; });
    }

    std::vector<transport::CatalogEvent> events() const
    {
        std::lock_guard lock(mutex_);
        return events_;
    }

private:
    bool record(transport::CatalogEvent const& event)
    {
        std::lock_guard lock(mutex_);
        events_.push_back(event);
        return true;
    }

    mutable std::mutex mutex_;
    std::vector<transport::CatalogEvent> events_;
    std::jthread subscriber_; // Last, so it stops before the data it writes.
};

void testSnapshotThenLiveEvents()
{
    TestCatalogServer server(address);
    GrpcCatalogClient client(address);
    EventRecorder recorder(client);

    CHECK(recorder.waitForCount(1));
    server.service().createTable(idTable("live"));
    CHECK(recorder.waitForCount(2));
    server.service().dropTable("live");
    CHECK(recorder.waitForCount(3));

    auto const events = recorder.events();
    auto const* full = std::get_if<transport::CatalogSnapshotEvent>(&events[0].payload);
    CHECK(full && full->tables.size() == 2 && events[0].version == 1);
    CHECK(std::holds_alternative<transport::TableCreatedEvent>(events[1].payload));
    CHECK(events[1].version == 2);
    CHECK(std::holds_alternative<transport::TableDroppedEvent>(events[2].payload));
    CHECK(events[2].version == 3);
}

void testRecoversAfterRestart()
{
    auto const database = fs::temp_directory_path() / ("hega_pubsub_" + std::to_string(getpid()) + ".db");
    fs::remove(database);

    auto server = std::make_unique<TestCatalogServer>(address, database);
    GrpcCatalogClient client(address);
    CatalogCache cache(client);
    cache.initialize();
    cache.startSubscription();

    auto cacheHas = [&](std::string const& name) {
        return cache.catalog().findTable(name) != nullptr;
    };

    server->service().createTable(idTable("before"));
    CHECK(waitUntil([&] { return cacheHas("before"); }));

    server.reset();
    CHECK(cacheHas("before")); // Still usable while the service is down.

    server = std::make_unique<TestCatalogServer>(address, database);
    server->service().createTable(idTable("after"));
    CHECK(waitUntil([&] { return cacheHas("after"); }));
    CHECK(cacheHas("before"));

    // Restart without the database: the version goes backwards.
    server.reset();
    server = std::make_unique<TestCatalogServer>(address);
    CHECK(waitUntil([&] { return cache.catalog().version() == 1; }));
    CHECK(!cacheHas("before"));

    cache.stopSubscription();
    server.reset();
    fs::remove(database);
}

void testQueriesDuringUpdates()
{
    // A tiny log, so a slow subscriber also takes the full snapshot path.
    TestCatalogServer server(address, { }, 2);
    GrpcCatalogClient client(address);
    CatalogCache cache(client);
    cache.initialize();
    cache.startSubscription();

    hegadb::test::runQueriesDuringUpdates(cache, server.service(), 200);

    cache.stopSubscription();
}

}

int main()
{
    testSnapshotThenLiveEvents();
    testRecoversAfterRestart();
    testQueriesDuringUpdates();
    std::cout << "All gRPC pub/sub tests passed.\n";
}
