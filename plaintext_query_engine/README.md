# Plaintext query engine

Runs queries over rows that are **already decrypted**: filter by mask, join two
tables, choose columns. It's a C++20 library, and a gRPC service around it.

HEGA-DB's server filters encrypted data. This engine does the part that is much
faster in plaintext, such as the join, on the side that holds the key. It never
sees a key or a ciphertext, and it stores nothing.

| You want to | Read |
| --- | --- |
| Run the service, or find out why it misbehaves | [docs/runbook.md](docs/runbook.md) |
| Call it, or change its code | [docs/interface.md](docs/interface.md), the contract |
| Know how fast it is, and γ for the cost model | [docs/measurements.md](docs/measurements.md) |
| See what was delivered and what's open | [docs/release-v0.1.md](docs/release-v0.1.md) |
| See how the project tested before the engine | [docs/baseline.md](docs/baseline.md) |

## Build

You need CMake 3.20, a C++20 compiler, gRPC, protobuf and spdlog. The engine
alone needs neither OpenFHE nor ANTLR. From the root of the repository:

```bash
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DHEGADB_BUILD_CATALOG=OFF -DHEGADB_BUILD_SERVER=OFF -DHEGADB_BUILD_CLIENT=OFF -DHEGADB_BUILD_TESTS=OFF
```

```bash
cmake --build build-release --target plaintext_query_engine_microservice -j 4
```

| CMake setting | Default | Effect |
| --- | --- | --- |
| `CMAKE_BUILD_TYPE` | empty | use `Release` to run or measure, `Debug` with a sanitizer |
| `HEGADB_BUILD_PLAINTEXT_QUERY_ENGINE` | `ON` | the engine and its service |
| `HEGADB_BUILD_TESTS` | `ON` | needs the catalog, server and client too, and so OpenFHE and ANTLR |
| `PQE_BUILD_BENCH` | `OFF` | the join benchmark |
| `PQE_SANITIZE` | empty | `address` (with undefined behaviour) or `thread` |

## Run

```bash
./build-release/plaintext_query_engine/plaintext_query_engine_microservice
```

It listens on `127.0.0.1:50053`. `--help` lists the settings. Everything else
about running it is in the [runbook](docs/runbook.md).

## Call it

```cpp
#include <hegadb/transport/EngineClientTransportFactory.h>

using namespace hegadb::transport;

auto const client = EngineClientTransportFactory::createGrpc("127.0.0.1:50053");

EngineRequest request;
request.requestId = "query-1";      // appears in the log: no data in here
request.tables = { users, orders }; // EngineTable: name, columns, rows
request.masks = { { "users", { 1, 0, 1 } } };
request.join = EngineJoin { "users", "id", "orders", "user_id" };
request.projection = { "users.name", "orders.amount" };

EngineStatus const status = client->executeStream(request, [](EngineResultBatch const& batch) {
    // use batch.rows
    return true; // false cancels the query
});
```

Link `hegadb_engine_client_transport`. A query that fails gives a `status` that
isn't ok. A *call* that fails (no server, broken connection) throws
`std::runtime_error`. See [the contract](docs/interface.md#transport-interfaces).

In the same process, without gRPC: link `hegadb_plaintext_query_engine`, fill a
`Plan` and call `execute(plan)`. See [Plans](docs/interface.md#plans-and-the-engine-facade).

## The rules people trip over

- **No conversions.** The types are Integer, Float, String and Boolean. A join
  needs the same type on both sides, and a Float can't be a key.
  [All rules](docs/interface.md#which-comparisons-are-allowed)
- **NULL never matches,** not even another NULL. A row whose join key is NULL
  isn't in the result. [NULL](docs/interface.md#null)
- **A mask has one flag per row of its table,** exactly as many as rows.
- **Names are case-sensitive.** With a join, projected names are qualified:
  `users.name`.
- **After an error, throw away the rows you already have.** They arrive in
  batches, and only the last message says whether the query succeeded.

## Where things are

| Folder | Contents | Knows gRPC |
| --- | --- | --- |
| `include/`, `src/` | the engine: types, tables, expressions, operators, plans, limits, metrics | no |
| `service/` | settings, request mapping, logging, the request handler, `main.cpp` | no |
| `bench/` | the join benchmark | no |
| `docs/` | the documents above | |
| `../transport/` | `Engine*` files: client, server and wire messages | yes |
| `../tests/plaintext_query_engine/` | all tests | |

## Test

This needs a full build, with OpenFHE and ANTLR:

```bash
cmake -S . -B build && cmake --build build --target pqe_tests pqe_service_tests -j 4
```

```bash
./build/tests/plaintext_query_engine/pqe_tests --gtest_brief=1 && ./build/tests/plaintext_query_engine/pqe_service_tests --gtest_brief=1
```

For a sanitizer build, use its own directory and add
`-DCMAKE_BUILD_TYPE=Debug -DPQE_SANITIZE=address` (or `thread`) to the first
command.
