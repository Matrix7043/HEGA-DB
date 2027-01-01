// Plan step 13: the metrics registry on its own.
//
// Contract: docs/interface.md, "Monitoring".

#include <hegadb/plaintext_query_engine/Metrics.h>
#include <hegadb/plaintext_query_engine/Status.h>

#include "metrics_text.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <map>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

namespace {

using namespace hegadb::plaintext;
using namespace std::chrono_literals;
using testing_support::MetricsText;
using testing_support::parseMetrics;

static_assert(!std::is_copy_constructible_v<Metrics>, "two copies would each count half");

MetricsText read(Metrics const& metrics, std::size_t bytesInUse = 0)
{
    return parseMetrics(metrics.render(bytesInUse));
}

std::vector<std::string> const kBounds {
    "0.001", "0.002", "0.005", "0.01", "0.02", "0.05", "0.1", "0.2", "0.5", "1", "2", "5", "+Inf"
};

} // namespace

TEST(MetricsTest, EverythingIsThereAndZeroAtTheStart)
{
    Metrics const metrics;
    MetricsText const text = read(metrics);
    for (auto const& [series, value] : text.samples) {
        EXPECT_EQ(value, 0) << series;
    }
    // 5 single values, 7 error codes, 13 buckets, sum and count.
    EXPECT_EQ(text.samples.size(), 5U + 7U + 13U + 2U);
}

TEST(MetricsTest, NamesAndTypes)
{
    std::map<std::string, std::string> const expected {
        { "hegadb_engine_queries_total", "counter" },
        { "hegadb_engine_errors_total", "counter" },
        { "hegadb_engine_rows_in_total", "counter" },
        { "hegadb_engine_rows_out_total", "counter" },
        { "hegadb_engine_batches_sent_total", "counter" },
        { "hegadb_engine_memory_bytes_in_use", "gauge" },
        { "hegadb_engine_query_duration_seconds", "histogram" },
    };
    MetricsText const text = read(Metrics { });
    EXPECT_EQ(text.types, expected);
    for (auto const& [name, type] : expected) {
        EXPECT_TRUE(text.help.contains(name)) << name;
    }
}

TEST(MetricsTest, TypeComesBeforeItsSamples)
{
    std::string const text = Metrics { }.render(0);
    for (std::string const name : { "hegadb_engine_queries_total", "hegadb_engine_errors_total", "hegadb_engine_query_duration_seconds" }) {
        std::size_t const type = text.find("# TYPE " + name + " ");
        std::size_t const sample = text.find("\n" + name);
        ASSERT_NE(type, std::string::npos) << name;
        ASSERT_NE(sample, std::string::npos) << name;
        EXPECT_LT(type, sample) << name;
    }
}

TEST(MetricsTest, QueriesAndRowsIn)
{
    Metrics metrics;
    metrics.recordQuery(10);
    metrics.recordQuery(0);
    metrics.recordQuery(5);
    MetricsText const text = read(metrics);
    EXPECT_EQ(text.at("hegadb_engine_queries_total"), 3);
    EXPECT_EQ(text.at("hegadb_engine_rows_in_total"), 15);
    EXPECT_EQ(text.at("hegadb_engine_rows_out_total"), 0);
}

TEST(MetricsTest, BatchesAndRowsOut)
{
    Metrics metrics;
    metrics.recordBatch(1024);
    metrics.recordBatch(7);
    MetricsText const text = read(metrics);
    EXPECT_EQ(text.at("hegadb_engine_batches_sent_total"), 2);
    EXPECT_EQ(text.at("hegadb_engine_rows_out_total"), 1031);
    EXPECT_EQ(text.at("hegadb_engine_rows_in_total"), 0);
}

TEST(MetricsTest, LargeCountsArePrintedInFull)
{
    Metrics metrics;
    metrics.recordQuery(12'345'678'901);
    EXPECT_NE(metrics.render(0).find("hegadb_engine_rows_in_total 12345678901\n"), std::string::npos);
}

TEST(MetricsTest, EachErrorCodeHasItsOwnCounter)
{
    std::vector<StatusCode> const codes {
        StatusCode::InvalidArgument, StatusCode::NotFound, StatusCode::AlreadyExists, StatusCode::TypeMismatch,
        StatusCode::ResourceExhausted, StatusCode::DeadlineExceeded, StatusCode::Internal
    };
    Metrics metrics;
    for (std::size_t i = 0; i < codes.size(); ++i) {
        for (std::size_t n = 0; n <= i; ++n) {
            metrics.recordError(codes[i]);
        }
    }
    MetricsText const text = read(metrics);
    for (std::size_t i = 0; i < codes.size(); ++i) {
        EXPECT_EQ(text.errors(std::string(toString(codes[i]))), static_cast<double>(i + 1));
    }
}

TEST(MetricsTest, OkAndUnknownCodesArentCounted)
{
    Metrics metrics;
    metrics.recordError(StatusCode::Ok);
    metrics.recordError(static_cast<StatusCode>(99));
    MetricsText const text = read(metrics);
    EXPECT_FALSE(text.samples.contains("hegadb_engine_errors_total{code=\"Ok\"}"));
    for (auto const& [series, value] : text.samples) {
        EXPECT_EQ(value, 0) << series;
    }
}

TEST(MetricsTest, MemoryIsWhatTheCallerSays)
{
    Metrics const metrics;
    EXPECT_EQ(read(metrics, 4096).at("hegadb_engine_memory_bytes_in_use"), 4096);
    EXPECT_EQ(read(metrics, 0).at("hegadb_engine_memory_bytes_in_use"), 0) << "a gauge goes down again";
}

TEST(LatencyHistogramTest, BucketsAreCumulative)
{
    Metrics metrics;
    metrics.recordLatency(3ms);
    metrics.recordLatency(3ms);
    metrics.recordLatency(300ms);
    MetricsText const text = read(metrics);
    std::vector<double> const expected { 0, 0, 2, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3 };
    for (std::size_t i = 0; i < kBounds.size(); ++i) {
        EXPECT_EQ(text.bucket(kBounds[i]), expected[i]) << "le=" << kBounds[i];
    }
}

TEST(LatencyHistogramTest, ExactlyOnABoundBelongsToIt)
{
    std::vector<std::chrono::milliseconds> const limits { 1ms, 2ms, 5ms, 10ms, 20ms, 50ms, 100ms, 200ms, 500ms, 1s, 2s, 5s };
    for (std::size_t i = 0; i < limits.size(); ++i) {
        Metrics metrics;
        metrics.recordLatency(limits[i]);
        metrics.recordLatency(limits[i] + 1ns);
        MetricsText const text = read(metrics);
        EXPECT_EQ(text.bucket(kBounds[i]), 1) << "le=" << kBounds[i];
        EXPECT_EQ(text.bucket(kBounds[i + 1]), 2) << "le=" << kBounds[i + 1];
    }
}

TEST(LatencyHistogramTest, VeryShortAndVeryLong)
{
    Metrics metrics;
    metrics.recordLatency(0ns);
    metrics.recordLatency(1h);
    MetricsText const text = read(metrics);
    EXPECT_EQ(text.bucket("0.001"), 1);
    EXPECT_EQ(text.bucket("5"), 1);
    EXPECT_EQ(text.bucket("+Inf"), 2);
}

TEST(LatencyHistogramTest, SumInSecondsAndCount)
{
    Metrics metrics;
    metrics.recordLatency(1500ms);
    metrics.recordLatency(2ms);
    metrics.recordLatency(30us);
    MetricsText const text = read(metrics);
    EXPECT_NEAR(text.at("hegadb_engine_query_duration_seconds_sum"), 1.50203, 1e-6);
    EXPECT_EQ(text.at("hegadb_engine_query_duration_seconds_count"), 3);
}

TEST(MetricsThreadTest, NothingIsLost)
{
    constexpr int kThreads = 8;
    constexpr int kRounds = 5000;
    Metrics metrics;
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([&metrics] {
            for (int i = 0; i < kRounds; ++i) {
                metrics.recordQuery(2);
                metrics.recordBatch(3);
                metrics.recordError(StatusCode::NotFound);
                metrics.recordLatency(1ms);
            }
        });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    double const total = kThreads * kRounds;
    MetricsText const text = read(metrics);
    EXPECT_EQ(text.at("hegadb_engine_queries_total"), total);
    EXPECT_EQ(text.at("hegadb_engine_rows_in_total"), total * 2);
    EXPECT_EQ(text.at("hegadb_engine_rows_out_total"), total * 3);
    EXPECT_EQ(text.at("hegadb_engine_batches_sent_total"), total);
    EXPECT_EQ(text.errors("NotFound"), total);
    EXPECT_EQ(text.bucket("0.001"), total);
    EXPECT_NEAR(text.at("hegadb_engine_query_duration_seconds_sum"), total / 1000, 1e-6);
}

// Prometheus takes a count that differs from the +Inf bucket for an error.
TEST(MetricsThreadTest, CountEqualsInfWhileOthersWrite)
{
    Metrics metrics;
    std::thread writer([&metrics] {
        for (int i = 0; i < 50'000; ++i) {
            metrics.recordLatency(1ms);
        }
    });
    for (int i = 0; i < 100; ++i) {
        MetricsText const text = read(metrics);
        EXPECT_EQ(text.bucket("+Inf"), text.at("hegadb_engine_query_duration_seconds_count"));
        EXPECT_LE(text.bucket("0.001"), text.bucket("+Inf"));
    }
    writer.join();
}
