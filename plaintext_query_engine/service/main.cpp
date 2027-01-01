#include <hegadb/logging/Logger.h>
#include <hegadb/logging/LoggingConfig.h>
#include <hegadb/plaintext_query_engine/service/Config.h>
#include <hegadb/plaintext_query_engine/service/EngineService.h>
#include <hegadb/transport/EngineServerTransport.h>
#include <hegadb/transport/EngineServerTransportFactory.h>

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {

constexpr char const* kUsage = R"(Usage: plaintext_query_engine_microservice [flags]

  --listen <address>            default 127.0.0.1:50053   HEGADB_ENGINE_LISTEN
  --log-level <level>           default info              HEGADB_ENGINE_LOG_LEVEL
  --batch-size <rows>           default 1024              HEGADB_ENGINE_BATCH_SIZE
  --max-input-rows <n>          default 1000000           HEGADB_ENGINE_MAX_INPUT_ROWS
  --max-input-bytes <n>         default 256 MiB           HEGADB_ENGINE_MAX_INPUT_BYTES
  --max-result-rows <n>         default 1000000           HEGADB_ENGINE_MAX_RESULT_ROWS
  --max-result-bytes <n>        default 256 MiB           HEGADB_ENGINE_MAX_RESULT_BYTES
  --max-concurrent-queries <n>  default 8                 HEGADB_ENGINE_MAX_CONCURRENT_QUERIES
  --memory-budget-bytes <n>     default 1 GiB             HEGADB_ENGINE_MEMORY_BUDGET_BYTES
  --query-timeout-ms <n>        default 30000             HEGADB_ENGINE_QUERY_TIMEOUT_MS
  --help                        show this text

A flag beats its environment variable.
)";

std::optional<std::string> readEnvironment(std::string const& name)
{
    char const* const value = std::getenv(name.c_str());
    if (value == nullptr) {
        return std::nullopt;
    }
    return value;
}

void run(hegadb::plaintext::service::Config const& config)
{
    hegadb::logging::LoggingConfig loggingConfig;
    loggingConfig.level = hegadb::logging::logLevelEnumParser(config.logLevel);
    hegadb::logging::initialize(loggingConfig);

    auto const server = hegadb::transport::EngineServerTransportFactory::createGrpc(config.listenAddress);
    auto const resources = std::make_shared<hegadb::plaintext::service::EngineResources>(config.limits);
    server->setRequestHandler(hegadb::plaintext::service::makeRequestHandler(config.limits, resources));
    server->setMetricsProvider([resources] { return resources->metrics.render(resources->memory.bytesInUse()); });
    server->start();
    hegadb::logging::info("Plaintext query engine listening on {}", server->address());
    server->wait();
}

}

int main(int argc, char** argv)
{
    try {
        std::vector<std::string> const args(argv + 1, argv + argc);
        if (std::find(args.begin(), args.end(), "--help") != args.end()) {
            std::cout << kUsage;
            return EXIT_SUCCESS;
        }

        auto const config = hegadb::plaintext::service::loadConfig(args, readEnvironment);
        if (!config.ok()) {
            std::cerr << config.status().message() << "\n\n"
                      << kUsage;
            return EXIT_FAILURE;
        }

        run(config.value());
    } catch (std::exception const& error) {
        std::cerr << "plaintext query engine: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
