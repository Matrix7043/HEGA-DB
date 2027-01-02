#pragma once

#include "hegadb/catalog/CatalogAdapter.h"
#include "hegadb/catalog/SubscribeHandler.h"
#include "hegadb/catalog/service/CatalogEventHub.h"
#include "hegadb/catalog/service/CatalogService.h"
#include "hegadb/catalog/service/SampleTables.h"
#include "hegadb/transport/CatalogServerTransportFactory.h"

#include <filesystem>
#include <memory>
#include <string>

namespace hegadb::test {

// The catalog microservice, wired as in service/main.cpp, inside the test process.
class TestCatalogServer {
public:
    // An empty database path gives an in-memory service.
    explicit TestCatalogServer(std::string const& address,
        std::filesystem::path const& database = { }, std::size_t log_size = 128)
        : hub_(std::make_shared<catalog::service::CatalogEventHub>(log_size))
        , service_(makeService(database, hub_))
    {
        auto handlers = std::make_shared<transport::grpc::CatalogServiceImpl>();
        handlers->setGetCatalogHandler(
            [this] { return catalog::CatalogAdapter::toTransport(*service_->snapshot()); });
        handlers->setSubscribeHandler(catalog::makeSubscribeHandler(*hub_));
        server_ = transport::CatalogServerTransportFactory::createGrpc(address, handlers);
        server_->start();
    }

    TestCatalogServer(TestCatalogServer const&) = delete;
    TestCatalogServer& operator=(TestCatalogServer const&) = delete;

    // The hub goes first: server shutdown waits for open Subscribe calls.
    ~TestCatalogServer()
    {
        hub_->shutdown();
        server_->shutdown();
    }

    catalog::service::CatalogService& service() { return *service_; }

private:
    static std::unique_ptr<catalog::service::CatalogService> makeService(
        std::filesystem::path const& database,
        std::shared_ptr<catalog::service::CatalogEventHub> hub)
    {
        using catalog::service::CatalogService;
        if (database.empty())
            return std::make_unique<CatalogService>(std::move(hub), catalog::service::sampleTables());
        return std::make_unique<CatalogService>(
            database, std::move(hub), catalog::service::sampleTables());
    }

    std::shared_ptr<catalog::service::CatalogEventHub> hub_;
    std::unique_ptr<catalog::service::CatalogService> service_;
    std::unique_ptr<transport::CatalogServerTransport> server_;
};

}
