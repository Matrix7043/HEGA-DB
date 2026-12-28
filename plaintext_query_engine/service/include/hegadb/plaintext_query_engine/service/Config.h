#ifndef PLAINTEXT_QUERY_ENGINE_SERVICE_CONFIG_H
#define PLAINTEXT_QUERY_ENGINE_SERVICE_CONFIG_H

#include <hegadb/plaintext_query_engine/Plan.h>
#include <hegadb/plaintext_query_engine/Result.h>

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace hegadb::plaintext::service {

struct Limits {
    std::size_t batchSize { kDefaultBatchSize };
    std::size_t maxInputRows { 1'000'000 }; // over all tables of one request
};

struct Config {
    // This machine only: requests hold decrypted rows, and the connection is
    // not encrypted.
    std::string listenAddress { "127.0.0.1:50053" };
    std::string logLevel { "info" };
    Limits limits;
};

// Looks up one environment variable; nullopt when it isn't set. A function, so
// tests don't have to change the real environment.
using Environment = std::function<std::optional<std::string>(std::string const& name)>;

// Defaults, then environment variables, then flags: the later one wins.
// args doesn't include the program name.
Result<Config> loadConfig(std::vector<std::string> const& args, Environment const& env);

}

#endif // !PLAINTEXT_QUERY_ENGINE_SERVICE_CONFIG_H
