// Join benchmark (step 7): measures plaintext hash-join throughput, to give
// the cost model its gamma (report Table 6.3).
//
// For n = 10^3 ... 10^6 it builds two synthetic tables,
//     users  (id Integer, name String)                   n rows, id = 0 ... n-1
//     orders (id Integer, user_id Integer, amount Float) n rows, user_id uniform in [0, n)
// and times execute() on
//     HashJoinOperator { build: Scan(users) on id, probe: Scan(orders) on user_id }
//
//     throughput = (build rows + probe rows) / seconds     gamma = 1 / throughput  (s/row)
//
// Only execute() is timed, not the table generation. Each size runs several
// times and the fastest run is kept: noise (other processes, a cold cache)
// only ever makes a run slower. The seed is fixed, so every run of the
// program times the same tables.
//
// Not part of ctest. Build in Release:
//     cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DPQE_BUILD_BENCH=ON
//     cmake --build build-release --target pqe_join_bench
//     ./build-release/plaintext_query_engine/pqe_join_bench

#include <hegadb/plaintext_query_engine/DataType.h>
#include <hegadb/plaintext_query_engine/Execute.h>
#include <hegadb/plaintext_query_engine/HashJoinOperator.h>
#include <hegadb/plaintext_query_engine/Result.h>
#include <hegadb/plaintext_query_engine/ScanOperator.h>
#include <hegadb/plaintext_query_engine/Schema.h>
#include <hegadb/plaintext_query_engine/Status.h>
#include <hegadb/plaintext_query_engine/StatusMacros.h>
#include <hegadb/plaintext_query_engine/Table.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iostream>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace {

using hegadb::plaintext::ColumnDef;
using hegadb::plaintext::DataType;
using hegadb::plaintext::execute;
using hegadb::plaintext::HashJoinOperator;
using hegadb::plaintext::JoinInput;
using hegadb::plaintext::Result;
using hegadb::plaintext::ScanOperator;
using hegadb::plaintext::Schema;
using hegadb::plaintext::Status;
using hegadb::plaintext::Table;

constexpr std::array<std::size_t, 4> kSizes { 1'000, 10'000, 100'000, 1'000'000 };
constexpr std::size_t kBatchSize = 1024;
constexpr int kRuns = 5;
constexpr std::uint32_t kSeed = 42;

// learncpp 18.4: a stopwatch on the monotonic clock. steady_clock never jumps
// (system_clock can, when the wall clock is adjusted).
class Timer {
public:
    void reset() { start_ = Clock::now(); }

    double elapsedSeconds() const
    {
        return std::chrono::duration<double>(Clock::now() - start_).count();
    }

private:
    using Clock = std::chrono::steady_clock;
    Clock::time_point start_ { Clock::now() };
};

Result<Schema> makeSchema(std::vector<ColumnDef> const& columns)
{
    Schema schema;
    for (ColumnDef const& column : columns) {
        PQE_RETURN_IF_ERROR(schema.addColumn(column));
    }
    return schema;
}

Result<Table> makeUsers(std::size_t n)
{
    PQE_ASSIGN_OR_RETURN(Schema schema, makeSchema({ { "id", DataType::Integer }, { "name", DataType::String } }));
    Table users { "users", std::move(schema) };
    for (std::size_t i = 0; i < n; ++i) {
        PQE_RETURN_IF_ERROR(users.appendRow({ static_cast<std::int64_t>(i), "user" + std::to_string(i) }));
    }
    return users;
}

Result<Table> makeOrders(std::size_t n, std::mt19937& rng)
{
    PQE_ASSIGN_OR_RETURN(Schema schema,
        makeSchema({ { "id", DataType::Integer }, { "user_id", DataType::Integer }, { "amount", DataType::Float } }));
    Table orders { "orders", std::move(schema) };
    std::uniform_int_distribution<std::int64_t> userId { 0, static_cast<std::int64_t>(n) - 1 };
    std::uniform_real_distribution<double> amount { 1.0, 500.0 };
    for (std::size_t i = 0; i < n; ++i) {
        PQE_RETURN_IF_ERROR(orders.appendRow({ static_cast<std::int64_t>(i), userId(rng), amount(rng) }));
    }
    return orders;
}

struct Run {
    double seconds;
    std::size_t outputRows;
};

// One timed execute(). The plan is built fresh each time: it is cheap, and
// a ScanOperator only holds a reference to its table, so nothing is copied.
Result<Run> timeJoinOnce(Table const& users, Table const& orders)
{
    HashJoinOperator join {
        JoinInput { std::make_unique<ScanOperator>(users, kBatchSize), "users", "id" },
        JoinInput { std::make_unique<ScanOperator>(orders, kBatchSize), "orders", "user_id" },
    };

    Timer timer;
    Result<Table> result = execute(join);
    double const seconds = timer.elapsedSeconds();

    PQE_RETURN_IF_ERROR(result.status());
    return Run { seconds, result.value().rowCount() };
}

// The fastest of kRuns runs. Every run must return n rows: each order has a
// user, so the join keeps all n orders. Checking the count also means the
// result is used, so the compiler can't drop the work.
Result<double> bestSeconds(Table const& users, Table const& orders, std::size_t n)
{
    double best = 0.0;
    for (int run = 0; run < kRuns; ++run) {
        PQE_ASSIGN_OR_RETURN(Run const timed, timeJoinOnce(users, orders));
        if (timed.outputRows != n) {
            return Status::internal(std::format("expected {} joined rows, got {}", n, timed.outputRows));
        }
        if (run == 0 || timed.seconds < best) {
            best = timed.seconds;
        }
    }
    return best;
}

} // namespace

int main()
{
#ifndef NDEBUG
    std::cout << "warning: assertions are on (not a Release build); these numbers are not meaningful\n\n";
#endif
    std::cout << std::format("plaintext hash join: users JOIN orders ON users.id = orders.user_id\n"
                             "batch size {}, best of {} runs, seed {}\n\n",
        kBatchSize, kRuns, kSeed);
    std::cout << std::format("{:>9}  {:>10}  {:>9}  {:>12}  {:>14}\n", "n", "seconds", "out rows", "rows/s", "gamma (s/row)");

    std::mt19937 rng { kSeed };
    for (std::size_t const n : kSizes) {
        Result<Table> const users = makeUsers(n);
        if (!users.ok()) {
            std::cerr << "generating users failed: " << users.status().message() << '\n';
            return 1;
        }
        Result<Table> const orders = makeOrders(n, rng);
        if (!orders.ok()) {
            std::cerr << "generating orders failed: " << orders.status().message() << '\n';
            return 1;
        }

        Result<double> const seconds = bestSeconds(users.value(), orders.value(), n);
        if (!seconds.ok()) {
            std::cerr << std::format("join of n = {} failed: {}\n", n, seconds.status().message());
            return 1;
        }

        double const inputRows = static_cast<double>(users.value().rowCount() + orders.value().rowCount());
        double const throughput = inputRows / seconds.value();
        std::cout << std::format("{:>9}  {:>10.6f}  {:>9}  {:>12.0f}  {:>14.3e}\n",
            n, seconds.value(), n, throughput, 1.0 / throughput);
    }
    return 0;
}
