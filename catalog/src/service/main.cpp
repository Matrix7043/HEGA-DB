#include "hegadb/catalog/CatalogAdapter.h"
#include "hegadb/catalog/SubscribeHandler.h"
#include "hegadb/catalog/service/CatalogEventHub.h"
#include "hegadb/catalog/service/CatalogService.h"
#include "hegadb/catalog/service/SampleTables.h"
#include "hegadb/catalog/service/SchemaComparison.h"

#include "hegadb/transport/CatalogServerTransport.h"
#include "hegadb/transport/CatalogServerTransportFactory.h"
#include "hegadb/transport/grpc/CatalogServiceImpl.h"
#include "hegadb/transport/types/CatalogTypes.h"

#include <chrono>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <variant>

namespace {

struct Options {
    bool sample_tables = false;
    std::filesystem::path manifest_directory;
};

std::filesystem::path defaultManifestDirectory()
{
    char const* home = std::getenv("HOME");
    return std::filesystem::path(home ? home : ".") / ".hegadb" / "catalog";
}

Options parseOptions(int argc, char** argv)
{
    Options options { .manifest_directory = defaultManifestDirectory() };

    for (int i = 1; i < argc; ++i) {
        std::string const argument = argv[i];
        if (argument == "--sample-tables") {
            options.sample_tables = true;
        } else if (argument == "--manifests" && i + 1 < argc) {
            options.manifest_directory = argv[++i];
        } else {
            throw std::invalid_argument("usage: [--sample-tables] [--manifests <directory>]");
        }
    }
    return options;
}

// Only reports. Repair is manual: see catalog/README.md.
void reportStorageMismatches(
    hegadb::catalog::CatalogSnapshot const& catalog, std::filesystem::path const& directory)
{
    try {
        auto const storage = hegadb::catalog::service::readStorageSchema(directory);
        auto const mismatches = hegadb::catalog::service::findMismatches(catalog, storage);

        std::cout << "Storage check against " << directory << ": " << mismatches.size()
                  << " mismatch(es)\n";
        for (auto const& mismatch : mismatches) {
            std::cerr << "WARNING: " << mismatch << '\n';
        }
        if (!mismatches.empty()) {
            std::cerr << "To repair, see catalog/README.md\n";
        }
    } catch (std::exception const& ex) {
        std::cerr << "WARNING: storage check failed: " << ex.what() << '\n';
    }
}

}

int main(int argc, char** argv)
{
    try {
        auto hub = std::make_shared<hegadb::catalog::service::CatalogEventHub>();
        auto const options = parseOptions(argc, argv);
        hegadb::catalog::service::CatalogService catalog_service("data/catalog.db", hub,
            options.sample_tables ? hegadb::catalog::service::sampleTables()
                                  : hegadb::catalog::service::InitialTables { });
        reportStorageMismatches(*catalog_service.snapshot(), options.manifest_directory);

        auto grpc_service = std::make_shared<
            hegadb::transport::grpc::CatalogServiceImpl>();

        grpc_service->setGetCatalogVersionHandler(
            [&catalog_service] {
                return catalog_service.getCatalogVersion();
            });

        grpc_service->setGetTableHandler(
            [&catalog_service](
                std::string const& table_name)
                -> std::optional<
                    hegadb::transport::CatalogTable> {
                auto const table = catalog_service.getTable(table_name);

                if (table == nullptr) {
                    return std::nullopt;
                }

                return hegadb::catalog::CatalogAdapter::
                    toTransport(*table);
            });

        grpc_service->setGetCatalogHandler(
            [&catalog_service] {
                return hegadb::catalog::CatalogAdapter::
                    toTransport(*catalog_service.snapshot());
            });

        grpc_service->setCreateTableHandler(
            [&catalog_service](hegadb::transport::CatalogTable table) {
                auto version = catalog_service.createTable(hegadb::catalog::CatalogAdapter::fromTransport(table));
                return version;
            });

        grpc_service->setDropTableHandler(
            [&catalog_service](std::string const& table_name) {
                auto version = catalog_service.dropTable(table_name);
                return version;
            });

        grpc_service->setSubscribeHandler(
            hegadb::catalog::makeSubscribeHandler(*hub));

        auto server = hegadb::transport::CatalogServerTransportFactory::createGrpc(
        "0.0.0.0:50052",
        grpc_service);

        server->start();

        std::cout << "Catalog Service started on "
              << "0.0.0.0:50052\n";

        server->wait();

        std::cout << "Catalog Service stopped.\n";

        } catch (std::exception const& ex) {
            std::cerr << "Catalog Service error: "
                << ex.what() << '\n';
            return 1;
        }

    return 0;
}
