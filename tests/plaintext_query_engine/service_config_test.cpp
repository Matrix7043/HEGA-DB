// Plan steps 10 and 12: the service's configuration. The environment is passed in as
// a function, so no test touches the real one.
//
// Contract: docs/interface.md, "Configuration".

#include <hegadb/plaintext_query_engine/Plan.h>
#include <hegadb/plaintext_query_engine/service/Config.h>

#include <gtest/gtest.h>

#include <chrono>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace {

using namespace hegadb::plaintext;
using service::Config;
using service::loadConfig;

service::Environment env(std::map<std::string, std::string> variables = {})
{
    return [variables](std::string const& name) -> std::optional<std::string> {
        auto const found = variables.find(name);
        if (found == variables.end()) {
            return std::nullopt;
        }
        return found->second;
    };
}

void expectInvalid(Result<Config> const& config, std::string const& culprit)
{
    ASSERT_FALSE(config.ok()) << "expected an error naming " << culprit;
    EXPECT_EQ(config.status().code(), StatusCode::InvalidArgument);
    EXPECT_NE(config.status().message().find(culprit), std::string::npos) << config.status().message();
}

} // namespace

TEST(ServiceConfigTest, Defaults)
{
    Result<Config> const config = loadConfig({}, env());
    ASSERT_TRUE(config.ok()) << config.status().message();
    EXPECT_EQ(config.value().listenAddress, "127.0.0.1:50053") << "this machine only: the connection isn't encrypted";
    EXPECT_EQ(config.value().logLevel, "info");
    EXPECT_EQ(config.value().limits.batchSize, kDefaultBatchSize);
    EXPECT_EQ(config.value().limits.maxInputRows, 1'000'000U);
}

TEST(ServiceConfigTest, EnvironmentBeatsDefaults)
{
    Result<Config> const config = loadConfig({}, env({
                                                     { "HEGADB_ENGINE_LISTEN", "127.0.0.1:6000" },
                                                     { "HEGADB_ENGINE_LOG_LEVEL", "debug" },
                                                     { "HEGADB_ENGINE_BATCH_SIZE", "16" },
                                                     { "HEGADB_ENGINE_MAX_INPUT_ROWS", "500" },
                                                 }));
    ASSERT_TRUE(config.ok()) << config.status().message();
    EXPECT_EQ(config.value().listenAddress, "127.0.0.1:6000");
    EXPECT_EQ(config.value().logLevel, "debug");
    EXPECT_EQ(config.value().limits.batchSize, 16U);
    EXPECT_EQ(config.value().limits.maxInputRows, 500U);
}

TEST(ServiceConfigTest, FlagsBeatTheEnvironment)
{
    Result<Config> const config = loadConfig(
        { "--listen", "127.0.0.1:7000", "--log-level", "warn", "--batch-size", "32", "--max-input-rows", "9" },
        env({
            { "HEGADB_ENGINE_LISTEN", "127.0.0.1:6000" },
            { "HEGADB_ENGINE_LOG_LEVEL", "debug" },
            { "HEGADB_ENGINE_BATCH_SIZE", "16" },
            { "HEGADB_ENGINE_MAX_INPUT_ROWS", "500" },
        }));
    ASSERT_TRUE(config.ok()) << config.status().message();
    EXPECT_EQ(config.value().listenAddress, "127.0.0.1:7000");
    EXPECT_EQ(config.value().logLevel, "warn");
    EXPECT_EQ(config.value().limits.batchSize, 32U);
    EXPECT_EQ(config.value().limits.maxInputRows, 9U);
}

TEST(ServiceConfigTest, OneFlagLeavesTheOthersAlone)
{
    Result<Config> const config = loadConfig({ "--batch-size", "8" }, env({ { "HEGADB_ENGINE_LOG_LEVEL", "error" } }));
    ASSERT_TRUE(config.ok()) << config.status().message();
    EXPECT_EQ(config.value().limits.batchSize, 8U);
    EXPECT_EQ(config.value().logLevel, "error");
    EXPECT_EQ(config.value().listenAddress, "127.0.0.1:50053");
}

TEST(ServiceConfigTest, UnknownFlagIsInvalid)
{
    expectInvalid(loadConfig({ "--bogus", "1" }, env()), "--bogus");
}

TEST(ServiceConfigTest, FlagWithoutAValueIsInvalid)
{
    expectInvalid(loadConfig({ "--listen" }, env()), "--listen");
    expectInvalid(loadConfig({ "--batch-size", "8", "--log-level" }, env()), "--log-level");
}

TEST(ServiceConfigTest, EmptyAddressIsInvalid)
{
    expectInvalid(loadConfig({ "--listen", "" }, env()), "--listen");
}

TEST(ServiceConfigTest, EveryLogLevelOfTheLoggerIsAccepted)
{
    for (std::string const level : { "trace", "debug", "info", "warn", "error", "critical", "off" }) {
        Result<Config> const config = loadConfig({ "--log-level", level }, env());
        ASSERT_TRUE(config.ok()) << level;
        EXPECT_EQ(config.value().logLevel, level);
    }
}

TEST(ServiceConfigTest, UnknownLogLevelIsInvalid)
{
    expectInvalid(loadConfig({ "--log-level", "loud" }, env()), "--log-level");
}

TEST(ServiceConfigTest, NumbersMustBeWholeDecimalAndAtLeastOne)
{
    for (std::string const bad : { "0", "-1", "", "abc", "12abc", " 12", "1.5", "0x10", "99999999999999999999999" }) {
        SCOPED_TRACE("'" + bad + "'");
        expectInvalid(loadConfig({ "--batch-size", bad }, env()), "--batch-size");
        expectInvalid(loadConfig({ "--max-input-rows", bad }, env()), "--max-input-rows");
    }
}

TEST(ServiceConfigTest, ErrorFromTheEnvironmentNamesTheVariable)
{
    expectInvalid(loadConfig({}, env({ { "HEGADB_ENGINE_BATCH_SIZE", "many" } })), "HEGADB_ENGINE_BATCH_SIZE");
}

// ---------------------------------------------------------------------------
// The limits of step 12
// ---------------------------------------------------------------------------

TEST(ServiceConfigTest, LimitDefaults)
{
    service::Limits const limits;
    EXPECT_EQ(limits.maxInputBytes, 268'435'456U);
    EXPECT_EQ(limits.maxResultRows, 1'000'000U);
    EXPECT_EQ(limits.maxResultBytes, 268'435'456U);
    EXPECT_EQ(limits.maxConcurrentQueries, 8U);
    EXPECT_EQ(limits.memoryBudgetBytes, 1'073'741'824U);
    EXPECT_EQ(limits.queryTimeout, std::chrono::seconds(30));
}

// Every limit gets its own number, so two that are mixed up are noticed.
TEST(ServiceConfigTest, LimitsFromFlagsAndEnvironment)
{
    auto const check = [](Result<Config> const& config) {
        ASSERT_TRUE(config.ok()) << config.status().message();
        service::Limits const& limits = config.value().limits;
        EXPECT_EQ(limits.maxInputBytes, 11U);
        EXPECT_EQ(limits.maxResultRows, 12U);
        EXPECT_EQ(limits.maxResultBytes, 13U);
        EXPECT_EQ(limits.maxConcurrentQueries, 14U);
        EXPECT_EQ(limits.memoryBudgetBytes, 15U);
        EXPECT_EQ(limits.queryTimeout, std::chrono::milliseconds(16));
    };
    check(loadConfig({ "--max-input-bytes", "11", "--max-result-rows", "12", "--max-result-bytes", "13",
                         "--max-concurrent-queries", "14", "--memory-budget-bytes", "15", "--query-timeout-ms", "16" },
        env({ { "HEGADB_ENGINE_MAX_RESULT_ROWS", "99" } })));
    check(loadConfig({}, env({
                             { "HEGADB_ENGINE_MAX_INPUT_BYTES", "11" },
                             { "HEGADB_ENGINE_MAX_RESULT_ROWS", "12" },
                             { "HEGADB_ENGINE_MAX_RESULT_BYTES", "13" },
                             { "HEGADB_ENGINE_MAX_CONCURRENT_QUERIES", "14" },
                             { "HEGADB_ENGINE_MEMORY_BUDGET_BYTES", "15" },
                             { "HEGADB_ENGINE_QUERY_TIMEOUT_MS", "16" },
                         })));
}

TEST(ServiceConfigTest, BadLimitsAreInvalid)
{
    for (std::string const flag : { "--max-input-bytes", "--max-result-rows", "--max-result-bytes",
             "--max-concurrent-queries", "--memory-budget-bytes", "--query-timeout-ms" }) {
        for (std::string const bad : { "0", "-1", "1.5", "10s" }) {
            SCOPED_TRACE(flag + " " + bad);
            expectInvalid(loadConfig({ flag, bad }, env()), flag);
        }
    }
}

TEST(ServiceConfigTest, TimeoutIsAtMostADay)
{
    EXPECT_TRUE(loadConfig({ "--query-timeout-ms", "86400000" }, env()).ok());
    expectInvalid(loadConfig({ "--query-timeout-ms", "86400001" }, env()), "--query-timeout-ms");
    expectInvalid(loadConfig({ "--query-timeout-ms", "18446744073709551615" }, env()), "--query-timeout-ms");
}
