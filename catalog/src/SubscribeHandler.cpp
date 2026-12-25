#include "hegadb/catalog/SubscribeHandler.h"
#include "hegadb/catalog/CatalogAdapter.h"
#include <utility>

namespace hegadb::catalog {
namespace {
transport::CatalogEvent toWire(CatalogEvent const& event)
{
    transport::CatalogEvent out;
    out.version = event.version;
    if (auto const* s = std::get_if<SnapshotEvent>(&event.payload)) {
        auto description = CatalogAdapter::toTransport(*s->snapshot);
        out.payload = transport::CatalogSnapshotEvent { std::move(description.tables) };
    } else if (auto const* c = std::get_if<TableCreatedEvent>(&event.payload)) {
        out.payload = transport::TableCreatedEvent { CatalogAdapter::toTransport(c->table) };
    } else if (auto const* d = std::get_if<TableDroppedEvent>(&event.payload)) {
        out.payload = transport::TableDroppedEvent { d->table_name };
    }
    return out;
}
}

SubscribeHandler makeSubscribeHandler(CatalogFeed& feed)
{
    return [&feed](auto emit, auto is_cancelled) {
        SchemaVersion sent = 0; // 0 makes the feed return a full snapshot first
        while (!is_cancelled() && !feed.isStopped()) {
            auto next = feed.waitForNext(sent, std::chrono::milliseconds(500));
            if (!next) continue;
            if (!emit(toWire(*next))) break;
            sent = next->version;
        }
    };
}
}
