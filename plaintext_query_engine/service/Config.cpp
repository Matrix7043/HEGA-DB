#include <hegadb/plaintext_query_engine/Status.h>
#include <hegadb/plaintext_query_engine/StatusMacros.h>
#include <hegadb/plaintext_query_engine/service/Config.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace hegadb::plaintext::service {

namespace {

// In every setter, source is what the user wrote (a flag or a variable name),
// so the message points at the thing to fix.

Status parseCount(std::string const& source, std::string const& text, std::size_t& target)
{
    char const* const end = text.data() + text.size();
    std::size_t number = 0;
    auto const [stoppedAt, error] = std::from_chars(text.data(), end, number);
    if (error != std::errc { } || stoppedAt != end || number == 0) {
        return Status::invalidArgument(source + " must be a whole number of at least 1");
    }
    target = number;
    return Status();
}

Status setListenAddress(Config& config, std::string const& source, std::string const& text)
{
    if (text.empty()) {
        return Status::invalidArgument(source + " must not be empty");
    }
    config.listenAddress = text;
    return Status();
}

Status setLogLevel(Config& config, std::string const& source, std::string const& text)
{
    static constexpr std::array<std::string_view, 7> levels {
        "trace", "debug", "info", "warn", "error", "critical", "off"
    };
    if (std::find(levels.begin(), levels.end(), text) == levels.end()) {
        return Status::invalidArgument(source + " must be trace, debug, info, warn, error, critical or off");
    }
    config.logLevel = text;
    return Status();
}

Status setBatchSize(Config& config, std::string const& source, std::string const& text)
{
    return parseCount(source, text, config.limits.batchSize);
}

Status setMaxInputRows(Config& config, std::string const& source, std::string const& text)
{
    return parseCount(source, text, config.limits.maxInputRows);
}

struct Setting {
    std::string_view flag;
    std::string_view variable;
    Status (*set)(Config& config, std::string const& source, std::string const& text);
};

// A new setting is one line here plus its setter.
constexpr std::array<Setting, 4> kSettings { {
    { "--listen", "HEGADB_ENGINE_LISTEN", setListenAddress },
    { "--log-level", "HEGADB_ENGINE_LOG_LEVEL", setLogLevel },
    { "--batch-size", "HEGADB_ENGINE_BATCH_SIZE", setBatchSize },
    { "--max-input-rows", "HEGADB_ENGINE_MAX_INPUT_ROWS", setMaxInputRows },
} };

}

Result<Config> loadConfig(std::vector<std::string> const& args, Environment const& env)
{
    Config config;

    for (Setting const& setting : kSettings) {
        std::string const variable(setting.variable);
        std::optional<std::string> const text = env(variable);
        if (text.has_value()) {
            PQE_RETURN_IF_ERROR(setting.set(config, variable, text.value()));
        }
    }

    for (std::size_t i = 0; i < args.size(); i += 2) {
        std::string const& flag = args[i];
        auto const setting = std::find_if(kSettings.begin(), kSettings.end(),
            [&flag](Setting const& candidate) { return candidate.flag == flag; });
        if (setting == kSettings.end()) {
            return Status::invalidArgument("unknown flag '" + flag + "'");
        }
        if (i + 1 == args.size()) {
            return Status::invalidArgument(flag + " needs a value");
        }
        PQE_RETURN_IF_ERROR(setting->set(config, flag, args[i + 1]));
    }

    return config;
}

}
