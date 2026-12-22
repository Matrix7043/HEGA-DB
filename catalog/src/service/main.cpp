#include "hegadb/catalog/CatalogAdapter.h"
#include "hegadb/catalog/service/CatalogService.h"

#include "hegadb/transport/CatalogServerTransport.h"
#include "hegadb/transport/CatalogServerTransportFactory.h"
#include "hegadb/transport/grpc/CatalogServiceImpl.h"
#include "hegadb/transport/types/CatalogTypes.h"

#include <exception>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <chrono>
#include <variant>

int main()
{
    try {
        hegadb::catalog::service::CatalogService catalog_service("data/catalog.db");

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
                auto const* table = catalog_service.getTable(table_name);

                if (table == nullptr) {
                    return std::nullopt;
                }

                return hegadb::catalog::CatalogAdapter::
                    toTransport(*table);
            });

        grpc_service->setGetCatalogHandler(
            [&catalog_service] {
                return hegadb::catalog::CatalogAdapter::
                    toTransport(catalog_service.getCatalog());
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
            [&catalog_service](std::function<bool(hegadb::transport::CatalogEvent const&)> emit, std::function<bool()> is_cancelled) {
            auto& hub = catalog_service.eventHub();
            auto initial = hegadb::catalog::CatalogAdapter::toTransport(
            catalog_service.getCatalog());
            hegadb::catalog::SchemaVersion sent = initial.version;

            hegadb::transport::CatalogEvent first_event {
                .version = sent,
                .payload = hegadb::transport::CatalogSnapshotEvent {
                .tables = std::move(initial.tables)
                }
            };

            if (!emit(first_event)) {
                return;
            }

            while (!is_cancelled() && !hub.isStopped()) {
                auto next = hub.waitForNext(sent, std::chrono::milliseconds(500));
                if (!next.has_value()) {
                    continue;
                }

            hegadb::transport::CatalogEvent out;
            out.version = next->version;

            if (auto const* snap = std::get_if<hegadb::catalog::service::SnapshotEvent>(&next->payload)) {
                auto desc = hegadb::catalog::CatalogAdapter::toTransport(*snap->snapshot);
                out.payload = hegadb::transport::CatalogSnapshotEvent {
                    .tables = std::move(desc.tables)
                };
            } else if (auto const* created = std::get_if<hegadb::catalog::service::TableCreatedEvent>(&next->payload)) {
                out.payload = hegadb::transport::TableCreatedEvent {
                    .table = hegadb::catalog::CatalogAdapter::toTransport(created->table)
                };
            } else if (auto const* dropped = std::get_if<hegadb::catalog::service::TableDroppedEvent>(&next->payload)) {
                out.payload = hegadb::transport::TableDroppedEvent {
                    .table_name = dropped->table_name
                };
            }

            if (!emit(out)) {
                break;
            }
            sent = out.version;
                }
        
            });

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
