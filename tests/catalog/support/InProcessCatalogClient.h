#pragma once

#include "hegadb/catalog/CatalogAdapter.h"
#include "hegadb/catalog/SubscribeHandler.h"
#include "hegadb/catalog/service/CatalogService.h"
#include "hegadb/transport/CatalogClientTransport.h"

#include <string>
#include <utility>

namespace hegadb::test {

// Connects a client directly to the service and its subscribe handler.
class InProcessCatalogClient final : public transport::CatalogClientTransport {
public:
    InProcessCatalogClient(catalog::service::CatalogService& service, catalog::CatalogFeed& feed)
        : service_(service)
        , handler_(catalog::makeSubscribeHandler(feed))
    {
    }

    transport::CatalogVersion getCatalogVersion() override { return service_.getCatalogVersion(); }

    std::optional<transport::CatalogTable> getTable(std::string const& name) override
    {
        auto const table = service_.getTable(name);
        if (!table)
            return std::nullopt;
        return catalog::CatalogAdapter::toTransport(*table);
    }

    transport::CatalogDescription getCatalog() override
    {
        return catalog::CatalogAdapter::toTransport(*service_.snapshot());
    }

    void subscribe(std::function<bool(transport::CatalogEvent const&)> on_event,
        std::stop_token stop) override
    {
        handler_(std::move(on_event), [stop] { return stop.stop_requested(); });
    }

private:
    catalog::service::CatalogService& service_;
    catalog::SubscribeHandler handler_;
};

}
