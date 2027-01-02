#include "support/Check.h"

#include "hegadb/catalog/service/CatalogEventHub.h"

#include <memory>
#include <string>
#include <thread>
#include <unordered_map>
#include <variant>

using namespace hegadb::catalog;
using hegadb::catalog::service::CatalogEventHub;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

namespace {

std::shared_ptr<CatalogSnapshot const> snapshot(SchemaVersion version)
{
    return std::make_shared<CatalogSnapshot const>(
        version, std::unordered_map<std::string, TableSchema> { });
}

void publishCreated(CatalogEventHub& hub, SchemaVersion version)
{
    hub.publish({ version, TableCreatedEvent { TableSchema("t" + std::to_string(version), { }) } },
        snapshot(version));
}

void testNextEvent()
{
    CatalogEventHub hub;
    hub.reset(snapshot(1));

    auto first = hub.waitForNext(0, 1s);
    CHECK(first && first->version == 1);
    CHECK(std::holds_alternative<SnapshotEvent>(first->payload));

    publishCreated(hub, 2);
    publishCreated(hub, 3);

    for (SchemaVersion after : { 1, 2 }) {
        auto next = hub.waitForNext(after, 1s);
        CHECK(next && next->version == after + 1);
        CHECK(std::holds_alternative<TableCreatedEvent>(next->payload));
    }

    std::thread publisher([&] {
        std::this_thread::sleep_for(100ms);
        publishCreated(hub, 4);
    });
    auto woken = hub.waitForNext(3, 30s);
    publisher.join();
    CHECK(woken && woken->version == 4);
}

void testSnapshotWhenEventLeftLog()
{
    CatalogEventHub hub(2);
    hub.reset(snapshot(1));
    for (SchemaVersion version = 2; version <= 5; ++version)
        publishCreated(hub, version);

    auto behind = hub.waitForNext(1, 1s);
    CHECK(behind && behind->version == 5);
    auto const* full = std::get_if<SnapshotEvent>(&behind->payload);
    CHECK(full && full->snapshot->version() == 5);

    auto retained = hub.waitForNext(3, 1s);
    CHECK(retained && retained->version == 4);
    CHECK(std::holds_alternative<TableCreatedEvent>(retained->payload));
}

void testTimeout()
{
    CatalogEventHub hub;
    hub.reset(snapshot(1));

    auto const start = Clock::now();
    CHECK(!hub.waitForNext(1, 200ms));
    CHECK(Clock::now() - start >= 190ms);
    CHECK(!hub.isStopped());
}

void testShutdown()
{
    CatalogEventHub hub;
    hub.reset(snapshot(1));

    std::thread stopper([&] {
        std::this_thread::sleep_for(100ms);
        hub.shutdown();
    });
    auto const start = Clock::now();
    CHECK(!hub.waitForNext(1, 30s));
    CHECK(Clock::now() - start < 5s);
    stopper.join();

    CHECK(hub.isStopped());
    publishCreated(hub, 2);
    CHECK(!hub.waitForNext(1, 10ms));
}

}

int main()
{
    testNextEvent();
    testSnapshotWhenEventLeftLog();
    testTimeout();
    testShutdown();
    std::cout << "All event hub tests passed.\n";
}
