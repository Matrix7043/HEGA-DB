#include <hegadb/catalog/CatalogSnapshot.h>
#include <hegadb/catalog/TableSchema.h>
#include <hegadb/catalog/db-client/InMemoryCatalog.h>
#include <hegadb/crypto/OpenFHEContext.h>
#include <hegadb/server/storage/CatalogLoader.h>
#include <hegadb/logging/Logger.h>
#include <hegadb/logging/LoggingConfig.h>
#include <hegadb/server/api/ExecuteQueryReceiver.h>
#include <hegadb/server/execution/QueryExecutor.h>
#include <hegadb/server/monitoring/ResourceHeartbeat.h>
#include <hegadb/server/storage/StorageManager.h>
#include <hegadb/transport/CatalogMutationClientTransportFactory.h>
#include <hegadb/transport/ServerTransport.h>
#include <hegadb/transport/ServerTransportFactory.h>
#include <hegadb/transport/grpc/GrpcServer.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <unordered_map>

int main(int argc, char** argv)
{
    hegadb::logging::LoggingConfig logging_config;
    logging_config.console_enabled = true;
    logging_config.file_enabled = true;
    logging_config.file_path = "logs/hega-db.log";
    logging_config.level = spdlog::level::info;

    if (char const* log_file_env = std::getenv("HEGADB_LOG_FILE"); log_file_env && *log_file_env) {
        logging_config.file_path = log_file_env;
    }
    if (char const* log_level_env = std::getenv("HEGADB_LOG_LEVEL"); log_level_env && *log_level_env) {
        logging_config.level = hegadb::logging::logLevelEnumParser(log_level_env);
    }

    if (logging_config.file_enabled) {
        auto parent = std::filesystem::path(logging_config.file_path).parent_path();
        if (!parent.empty()) {
            std::error_code ec;
            std::filesystem::create_directories(parent, ec);
        }
    }

    hegadb::logging::initialize(logging_config);

    int heartbeat_sec = 30;
    if (char const* hb_env = std::getenv("HEGADB_HEARTBEAT_SEC"); hb_env && *hb_env) {
        heartbeat_sec = std::atoi(hb_env);
    }
    hegadb::server::monitoring::ResourceHeartbeat heartbeat { std::chrono::seconds(heartbeat_sec) };
    heartbeat.start();

    std::string server_address = "0.0.0.0:50051";

    hegadb::logging::info("Starting HEGA-DB Server on {}...", server_address);

    std::string home_dir = std::getenv("HOME") ? std::getenv("HOME") : ".";
    std::string data_dir = (argc > 1) ? argv[1] : (home_dir + "/.hegadb/data");
    std::string catalog_dir = (argc > 2) ? argv[2] : (home_dir + "/.hegadb/catalog");
    std::string catalog_service_address = (argc > 3) ? argv[3] : "0.0.0.0:50052";

    // ----------------------------------------------------------------
    // Catalog Mutation Client — for registering DDL changes with
    // the standalone Catalog Microservice.
    // ----------------------------------------------------------------
    std::shared_ptr<hegadb::transport::CatalogMutationClientTransport> catalog_mutation;
    try {
        catalog_mutation = hegadb::transport::CatalogMutationClientTransportFactory::createGrpc(catalog_service_address);
        hegadb::logging::info("Catalog mutation client initialized for {}", catalog_service_address);
    } catch (std::exception const& e) {
        hegadb::logging::warn("Could not initialize catalog mutation client for '{}': {}", catalog_service_address, e.what());
    }

    // ----------------------------------------------------------------
    // Catalog — load schema from on-disk manifests written by
    // hegadb_setup.  Falls back to an empty catalog if the directory
    // does not yet exist so the server still starts cleanly.
    // ----------------------------------------------------------------
    std::shared_ptr<hegadb::catalog::InMemoryCatalog> catalog;
    try {
        catalog = hegadb::server::storage::CatalogLoader::loadFromDirectory(catalog_dir);
        hegadb::logging::info("Catalog loaded from: {}", catalog_dir);
    } catch (std::exception const& e) {
        hegadb::logging::warn(
            "Could not load catalog from '{}': {} — starting with empty catalog",
            catalog_dir, e.what());

        std::unordered_map<std::string, hegadb::catalog::TableSchema> tables;
        auto snapshot = std::make_shared<hegadb::catalog::CatalogSnapshot const>(
            1, std::move(tables));
        catalog = std::make_shared<hegadb::catalog::InMemoryCatalog>(snapshot);
    }

    // ----------------------------------------------------------------
    // Crypto context
    // ----------------------------------------------------------------
    auto crypto_context = std::make_shared<hegadb::crypto::OpenFHEContext>();
    crypto_context->enableFeatures();

    // ----------------------------------------------------------------
    // Storage manager — file-based, reading encrypted segment files
    // written by hegadb_setup.  Falls back to a no-op stub on error.
    // ----------------------------------------------------------------
    std::shared_ptr<hegadb::server::storage::StorageManager> storage;
    try {
        storage = hegadb::server::storage::StorageManager::createFileStorage(
            data_dir, catalog_dir);
        hegadb::logging::info(
            "Storage initialized: data={} catalog={}", data_dir, catalog_dir);
    } catch (std::exception const& e) {
        hegadb::logging::warn(
            "Could not initialize file storage: {} — falling back to empty storage",
            e.what());

        class EmptyStorageManager : public hegadb::server::storage::StorageManager {

            class EmptyTable : public hegadb::server::storage::EncryptedTable {
                std::string name_;

            public:
                explicit EmptyTable(std::string n)
                    : name_(std::move(n))
                {
                }
                std::string const& getName() const override { return name_; }
                std::vector<std::string> getColumnNames() const override { return {}; }
                void open() override { }
                std::optional<hegadb::server::storage::EncryptedBatch>
                nextBatch() override { return std::nullopt; }
                void close() override { }
                size_t getRowCount() const override { return 0; }
            };

        public:
            std::unique_ptr<hegadb::server::storage::EncryptedTable>
            openTable(std::string const& table_name) override
            {
                return std::make_unique<EmptyTable>(table_name);
            }
        };

        storage = std::make_shared<EmptyStorageManager>();
    }

    // ----------------------------------------------------------------
    // Query executor and receiver
    // ----------------------------------------------------------------
    auto executor = std::make_shared<hegadb::server::QueryExecutor>(
        catalog, storage, crypto_context, catalog_mutation);

    auto receiver = std::make_shared<hegadb::server::ExecuteQueryReceiver>(
        catalog, executor);

    // ----------------------------------------------------------------
    // gRPC transport
    // ----------------------------------------------------------------
    auto server = hegadb::transport::ServerTransportFactory::createGrpc(server_address);

    server->setRequestHandler(
        [receiver](hegadb::protocol::ExecuteQuery const& request) {
            if (request.has_request_id())
                hegadb::logging::debug(
                    "Request ID: {}", request.request_id().value());
            return receiver->executeQuery(request);
        });

    server->start();
    hegadb::logging::info("HEGA-DB Server ready.");

    server->wait();

    heartbeat.stop();
    hegadb::logging::shutdown();

    return 0;
}
