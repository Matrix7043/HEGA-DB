#include <hegadb/plaintext_query_engine/Metrics.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string>
#include <string_view>

namespace hegadb::plaintext {

namespace {

struct Bound {
    std::chrono::milliseconds limit;
    std::string_view seconds; // as Prometheus shows it
};

constexpr std::array<Bound, 12> kLatencyBounds { {
    { std::chrono::milliseconds { 1 }, "0.001" },
    { std::chrono::milliseconds { 2 }, "0.002" },
    { std::chrono::milliseconds { 5 }, "0.005" },
    { std::chrono::milliseconds { 10 }, "0.01" },
    { std::chrono::milliseconds { 20 }, "0.02" },
    { std::chrono::milliseconds { 50 }, "0.05" },
    { std::chrono::milliseconds { 100 }, "0.1" },
    { std::chrono::milliseconds { 200 }, "0.2" },
    { std::chrono::milliseconds { 500 }, "0.5" },
    { std::chrono::milliseconds { 1000 }, "1" },
    { std::chrono::milliseconds { 2000 }, "2" },
    { std::chrono::milliseconds { 5000 }, "5" },
} };

void appendHeader(std::string& out, std::string_view name, std::string_view type, std::string_view help)
{
    out.append("# HELP ").append(name).append(" ").append(help).append("\n");
    out.append("# TYPE ").append(name).append(" ").append(type).append("\n");
}

void appendSample(std::string& out, std::string_view series, std::string_view value)
{
    out.append(series).append(" ").append(value).append("\n");
}

void appendSingle(std::string& out, std::string_view name, std::string_view type, std::string_view help, std::uint64_t value)
{
    appendHeader(out, name, type, help);
    appendSample(out, name, std::to_string(value));
}

// Whole numbers only: std::to_string(double) follows the locale.
std::string asSeconds(std::uint64_t microseconds)
{
    std::string const fraction = std::to_string(microseconds % 1'000'000);
    return std::to_string(microseconds / 1'000'000) + "." + std::string(6 - fraction.size(), '0') + fraction;
}

}

void Metrics::recordQuery(std::size_t rowsIn) noexcept
{
    queries_.fetch_add(1);
    rowsIn_.fetch_add(rowsIn);
}

void Metrics::recordBatch(std::size_t rowsOut) noexcept
{
    batches_.fetch_add(1);
    rowsOut_.fetch_add(rowsOut);
}

void Metrics::recordError(StatusCode code) noexcept
{
    auto const index = static_cast<std::size_t>(code);
    if (code != StatusCode::Ok && index < errors_.size()) {
        errors_[index].fetch_add(1);
    }
}

void Metrics::recordLatency(std::chrono::nanoseconds duration) noexcept
{
    static_assert(kLatencyBounds.size() == kBounds);
    // The first bound that is not below duration; the end is +Inf's bucket.
    auto const bound = std::find_if(kLatencyBounds.begin(), kLatencyBounds.end(),
        [duration](Bound const& candidate) { return duration <= candidate.limit; });
    buckets_[static_cast<std::size_t>(std::distance(kLatencyBounds.begin(), bound))].fetch_add(1);

    auto const microseconds = std::chrono::duration_cast<std::chrono::microseconds>(duration).count();
    latencyMicroseconds_.fetch_add(static_cast<std::uint64_t>(std::max<std::int64_t>(microseconds, 0)));
}

std::string Metrics::render(std::size_t memoryBytesInUse) const
{
    std::string out;
    appendSingle(out, "hegadb_engine_queries_total", "counter", "Queries received.", queries_.load());

    appendHeader(out, "hegadb_engine_errors_total", "counter", "Failed queries, by status code.");
    for (std::size_t i = 0; i < errors_.size(); ++i) {
        auto const code = static_cast<StatusCode>(i);
        if (code != StatusCode::Ok) {
            std::string const series = "hegadb_engine_errors_total{code=\"" + std::string(toString(code)) + "\"}";
            appendSample(out, series, std::to_string(errors_[i].load()));
        }
    }

    appendSingle(out, "hegadb_engine_rows_in_total", "counter", "Table rows received.", rowsIn_.load());
    appendSingle(out, "hegadb_engine_rows_out_total", "counter", "Result rows sent.", rowsOut_.load());
    appendSingle(out, "hegadb_engine_batches_sent_total", "counter", "Result batches with rows sent.", batches_.load());
    appendSingle(out, "hegadb_engine_memory_bytes_in_use", "gauge", "Bytes reserved from the memory budget.", memoryBytesInUse);

    std::string const name = "hegadb_engine_query_duration_seconds";
    appendHeader(out, name, "histogram", "Time from receiving a query to its end.");
    std::uint64_t upToHere = 0;
    for (std::size_t i = 0; i < buckets_.size(); ++i) {
        upToHere += buckets_[i].load();
        std::string const bound(i < kLatencyBounds.size() ? kLatencyBounds[i].seconds : "+Inf");
        appendSample(out, name + "_bucket{le=\"" + bound + "\"}", std::to_string(upToHere));
    }
    appendSample(out, name + "_sum", asSeconds(latencyMicroseconds_.load()));
    appendSample(out, name + "_count", std::to_string(upToHere)); // always equal to +Inf
    return out;
}

}
