#include "hegadb/catalog/Catalog.h"
#include "hegadb/catalog/CatalogAdapter.h"
#include "hegadb/catalog/db-client/InMemoryCatalog.h"
#include "hegadb/transport/CatalogClientTransport.h"
#include <hegadb/catalog/db-client/CatalogCache.h>
#include <memory>
#include <stdexcept>
#include <algorithm>
#include <chrono>
#include <exception>

namespace hegadb::catalog {

CatalogCache::CatalogCache(
    transport::CatalogClientTransport& client)
    : client_(client)
{
}

Catalog const& CatalogCache::catalog() const { return *catalog_; }

bool CatalogCache::refreshIfNeeded()
{

    auto remote_version = client_.getCatalogVersion();

    if (remote_version == catalog_->version()) {
        return false;
    }

    auto description = client_.getCatalog();

    auto snapshot = CatalogAdapter::fromTransport(description);

    catalog_->replaceSnapshot(std::move(snapshot));

    return true;
}

void CatalogCache::initialize()
{
    if (catalog_) {
        throw std::logic_error("CatalogCache is already initialized");
    }

    auto description = client_.getCatalog();
    auto snapshot = CatalogAdapter::fromTransport(description);

    catalog_ = std::make_shared<InMemoryCatalog>(std::move(snapshot));
}

std::shared_ptr<InMemoryCatalog> CatalogCache::sharedCatalog() const { return catalog_; }

void CatalogCache::startSubscription(ErrorHandler on_error)
{
    if (!catalog_) throw std::logic_error("CatalogCache must be initialized before subscribing");
    if (subscriber_.joinable()) return;
    on_error_ = std::move(on_error);
    subscriber_ = std::jthread([this](std::stop_token stop) { subscriptionLoop(stop); });
}

void CatalogCache::stopSubscription()
{
    if (subscriber_.joinable()) { subscriber_.request_stop(); subscriber_.join(); }
}

void CatalogCache::subscriptionLoop(std::stop_token stop)
{
    using namespace std::chrono_literals;
    auto backoff = 1s;
    while (!stop.stop_requested()) {
        synced_ = false;
        received_ = false;
        try {
            client_.subscribe(
                [this](transport::CatalogEvent const& e) { return onEvent(e); }, stop);
        } catch (std::exception const& e) {
            if (on_error_ && !stop.stop_requested()) on_error_(e.what());
        }
        if (received_) backoff = 1s;

        std::unique_lock<std::mutex> lock(wake_mutex_);
        wake_.wait_for(lock, stop, backoff, [] { return false; });   // sleeps, wakes on stop
        backoff = std::min<std::chrono::seconds>(backoff * 2, 30s);
    }
}

bool CatalogCache::onEvent(transport::CatalogEvent const& event)
{
    received_ = true;

    if (auto const* s = std::get_if<transport::CatalogSnapshotEvent>(&event.payload)) {
        transport::CatalogDescription d { event.version, s->tables };
        catalog_->replaceSnapshot(CatalogAdapter::fromTransport(d));
        synced_ = true;
    } else {
        if (!synced_ || event.version != last_version_ + 1) return false;   // gap: reconnect
        if (auto const* c = std::get_if<transport::TableCreatedEvent>(&event.payload))
            catalog_->applyTableCreated(event.version, CatalogAdapter::fromTransport(c->table));
        else if (auto const* d = std::get_if<transport::TableDroppedEvent>(&event.payload))
            catalog_->applyTableDropped(event.version, d->table_name);
    }

    last_version_ = event.version;
    return true;
}
}
