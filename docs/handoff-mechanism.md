# HEGA-DB: Handoff Mechanism, Logging & Metrics

## Table of Contents
1. [Handoff Mechanism](#1-handoff-mechanism)
2. [Protocol Changes](#2-protocol-changes)
3. [Server-Side Logging](#3-server-side-logging)
4. [Server-Side Metrics](#4-server-side-metrics)
5. [Client-Side Integration](#5-client-side-integration)
6. [Extending the System](#6-extending-the-system)

---

## 1. Handoff Mechanism

### Purpose

FHE operations are computationally expensive. The handoff mechanism allows the server to decide, per-request, whether to execute FHE operations itself or delegate them back to the client. The decision is based on real-time server state (CPU, memory, active query load), query complexity (predicate depth, number of comparisons), and optional hints from the client (available memory, CPU utilization, thread count).

The current default is always to execute on the server, preserving all existing behavior. The infrastructure is in place for a teammate to plug in a formula-based policy at any time.

### Design Patterns

| Pattern | Where Used | Why |
|---|---|---|
| **Strategy** | `HandoffPolicy` base class | Allows swap to a new formula with a one-line change in `main.cpp` |
| **Template Method** | `HandoffPolicy::decide()` | Fixed lifecycle (log → evaluate → log) that subclasses cannot break |
| **Builder** | `HandoffContextBuilder` | Assembles context from three independent sources without a large constructor |

### File Layout

```
server/
├── include/hegadb/server/handoff/
│   ├── HandoffDecision.h          # enum: ExecuteOnServer | ExecuteOnClient
│   ├── HandoffContext.h           # struct holding all inputs to the decision
│   ├── HandoffPolicy.h            # abstract base (Strategy + Template Method)
│   ├── DefaultHandoffPolicy.h     # concrete: always returns ExecuteOnServer
│   └── HandoffContextBuilder.h    # fluent builder
└── src/handoff/
    ├── HandoffPolicy.cpp           # decide(), onDecisionRequested(), onDecisionMade()
    └── HandoffContextBuilder.cpp   # withServerMetrics(), withClientHints(), withQueryProperties()
```

### HandoffContext

This struct is the sole input to any policy. It is assembled fresh per request by the builder.

```cpp
struct HandoffContext {
    // Live snapshot from ServerMetricsRegistry
    metrics::ServerMetrics server_metrics;

    // Decoded from ClientHints proto field (all zero if client is old)
    uint32_t client_available_threads      = 0;
    uint64_t client_available_memory_bytes = 0;
    double   client_cpu_utilization_pct    = 0.0;

    // Derived from the SelectStatement AST
    uint32_t predicate_depth         = 0;  // depth of nested AND/OR/NOT tree
    uint32_t num_predicates          = 0;  // count of ComparisonExpr nodes
    uint64_t estimated_row_count     = 0;  // 0 until catalog row stats are wired
    bool     has_join                = false;
    uint32_t num_projected_columns   = 0;  // 0 means SELECT *
};
```

### HandoffPolicy Lifecycle

`decide()` is `final` on the base class. Subclasses only implement `evaluate()`.

```cpp
// HandoffPolicy.cpp
HandoffDecision HandoffPolicy::decide(HandoffContext const& ctx) const {
    onDecisionRequested(ctx);   // logs: active queries, cpu%, depth, rows
    auto decision = evaluate(ctx);
    onDecisionMade(ctx, decision);  // logs: SERVER or CLIENT + same fields
    return decision;
}
```

Sample log output from one request:
```
[handoff] [debug] Handoff decision requested: active_queries=3 cpu=72.4% depth=2 rows=0
[handoff] [info]  Handoff decision: SERVER (server_cpu=72.4% active_queries=3 depth=2)
```

### DefaultHandoffPolicy

Always returns `ExecuteOnServer`. No configuration needed. This is what is wired in `main.cpp` today.

```cpp
class DefaultHandoffPolicy : public HandoffPolicy {
protected:
    HandoffDecision evaluate(HandoffContext const& ctx) const override {
        (void)ctx;
        return HandoffDecision::ExecuteOnServer;
    }
};
```

### Request Flow in ExecuteQueryReceiver

```
executeQueryStream()
        │
        ├─ HandoffContextBuilder
        │       .withServerMetrics()         ← live snapshot from registry
        │       .withClientHints(request)    ← decoded from field 7 of ExecuteQuery
        │       .withQueryProperties(stmt)   ← walks WHERE expression tree
        │       .build()
        │
        ├─ policy_->decide(ctx)
        │       └─ evaluate()  ← only thing a custom policy touches
        │
        ├─ ExecuteOnClient? ──► handleClientSideExecution()
        │                             (currently: runs FHE on server anyway,
        │                              sets execution_location = CLIENT,
        │                              TODO: return raw data for client to evaluate)
        │
        └─ ExecuteOnServer ──► executor_->executeStreaming()
                                      sets execution_location = SERVER
```

### Wiring in main.cpp

```cpp
// Default policy — change this one line to switch the formula:
auto policy = std::make_unique<handoff::DefaultHandoffPolicy>();

auto receiver = std::make_shared<ExecuteQueryReceiver>(
    catalog, executor, std::move(policy));
```

---

## 2. Protocol Changes

Two backward-compatible additions were made. Both use optional proto3 fields, so existing clients and servers that do not know about them continue to work unchanged.

### query.proto — ClientHints message and field 7

```protobuf
// Client capabilities and resource hints
message ClientHints {
  uint32 available_threads       = 1;  // hw_concurrency()
  uint64 available_memory_bytes  = 2;  // free RAM in bytes
  double cpu_utilization_pct     = 3;  // 0–100
}

message ExecuteQuery {
  ProtocolVersion             protocol_version = 1;
  RequestId                   request_id       = 2;
  Statement                   statement        = 3;
  repeated EncryptedParameter parameters       = 4;
  PublicKeys                  keys             = 5;
  ResultMode                  result_mode      = 6;

  ClientHints client_hints = 7;   // NEW: optional, zero-value if absent
}
```

Field 7 is optional. If a client does not populate it, `HandoffContextBuilder::withClientHints()` receives an all-zero `ClientHints` message and the context fields stay at their zero defaults. No existing client breaks.

### response.proto — ExecutionLocation enum and field 5

```protobuf
enum ExecutionLocation {
  EXECUTION_LOCATION_UNSPECIFIED = 0;
  EXECUTION_LOCATION_SERVER      = 1;
  EXECUTION_LOCATION_CLIENT      = 2;
}

message QueryResponse {
  ProtocolVersion   protocol_version   = 1;
  RequestId         request_id         = 2;
  Status            status             = 3;
  QueryResult       result             = 4;

  ExecutionLocation execution_location = 5;  // NEW
}
```

Field 5 is silently ignored by clients that do not read it (proto3 default behavior). A client that does read it uses it to know whether it should perform FHE evaluation locally (`EXECUTION_LOCATION_CLIENT`) or simply decrypt what came back (`EXECUTION_LOCATION_SERVER`).

---

## 3. Server-Side Logging

### ComponentLogger

Every server component has its own named spdlog logger. Each logger writes to the same underlying sinks as the root logger (console and/or file) but prefixes its messages with the component name, making it easy to filter logs in production.

```cpp
// ComponentLogger.h
class ComponentLogger {
public:
    // Returns a named logger. Thread-safe, creates on first call.
    static std::shared_ptr<spdlog::logger> get(std::string const& component);

    // Call once from main.cpp after logging::initialize().
    static void applyConfig(logging::LoggingConfig const& config);
};
```

Under the hood, `get()` uses a static mutex-guarded map. On first call for a component name it clones the sinks from `spdlog::default_logger()` and registers the new logger in spdlog's global registry. The log pattern used is:

```
[timestamp] [component_name] [level] message
```

Example output across components for a single query:

```
[2026-11-03 20:18:01.229] [receiver]  [info]  executeQueryStream: request_id=abc-001
[2026-11-03 20:18:01.229] [handoff]   [debug] Handoff decision requested: active_queries=0 cpu=30.0% depth=2 rows=0
[2026-11-03 20:18:01.229] [handoff]   [info]  Handoff decision: SERVER (server_cpu=30.0% active_queries=0 depth=2)
[2026-11-03 20:18:01.230] [executor]  [info]  executeStreaming: request_id=abc-001
[2026-11-03 20:18:01.231] [storage]   [debug] TableScanOperator: fetched batch with 64 rows
[2026-11-03 20:18:01.235] [filter]    [info]  FilterOperator: evaluating predicate on batch
[2026-11-03 20:18:01.238] [evaluator] [debug] evaluateOpOnDiff: completed for op=1
[2026-11-03 20:18:01.240] [executor]  [debug] executeStreaming: completed successfully
```

### Active Component Names

| Name | Used In | What it logs |
|---|---|---|
| `"receiver"` | `ExecuteQueryReceiver` | Request entry, request_id, handoff routing |
| `"executor"` | `QueryExecutor` | Query start/end, request_id, errors |
| `"evaluator"` | `ComparisonEvaluator` | Per-comparison op type and completion |
| `"filter"` | `FilterOperator` | Predicate evaluation per batch |
| `"storage"` | `TableScanOperator` | Batch fetches with row counts |
| `"handoff"` | `HandoffPolicy` | Decision inputs and outcome |

### Initialization in main.cpp

```cpp
logging::LoggingConfig config;
config.console_enabled = true;
config.level = spdlog::level::info;
logging::initialize(config);

// Apply same level/sinks to all component loggers:
metrics::ComponentLogger::applyConfig(config);
```

To change the log level, change `config.level` before calling `initialize()`. The component loggers inherit the level.

---

## 4. Server-Side Metrics

### ServerMetrics

A plain struct with 24 fields, zero-initialized. This is what the registry stores and what `snapshot()` returns.

```cpp
struct ServerMetrics {
    // Query throughput
    uint32_t active_query_count         = 0;
    uint64_t total_queries_executed     = 0;
    uint64_t total_queries_failed       = 0;

    // Latency (exponential moving average, alpha = 0.2)
    double   avg_query_latency_ms       = 0.0;
    double   peak_query_latency_ms      = 0.0;
    double   last_query_latency_ms      = 0.0;

    // HE evaluation load
    uint64_t total_he_multiplications   = 0;
    uint64_t total_he_additions         = 0;
    uint64_t total_he_relinearizations  = 0;
    double   avg_he_ops_per_query       = 0.0;
    double   avg_multiplicative_depth   = 0.0;
    double   last_multiplicative_depth  = 0.0;

    // Filter evaluation
    double   avg_filter_eval_ms         = 0.0;
    double   last_filter_eval_ms        = 0.0;
    uint64_t total_predicates_evaluated = 0;

    // Storage I/O
    double   avg_batch_load_ms          = 0.0;
    double   last_batch_load_ms         = 0.0;
    uint64_t total_bytes_read           = 0;
    uint64_t total_batches_loaded       = 0;

    // System resources (updated by background poller every 5 seconds)
    uint64_t used_memory_bytes          = 0;
    uint64_t available_memory_bytes     = 0;
    double   cpu_utilization_pct        = 0.0;

    int64_t  last_update_ns             = 0;
};
```

### ServerMetricsRegistry

Singleton with a `std::shared_mutex`. `update()` takes an exclusive write lock; `snapshot()` takes a shared read lock, so concurrent reads do not block each other.

```cpp
ServerMetricsRegistry& reg = ServerMetricsRegistry::instance();

// Write — lambda receives the struct by reference
reg.update([](ServerMetrics& m) {
    m.total_queries_executed++;
    m.avg_query_latency_ms = new_value;
});

// Read — returns a value copy safe to read without holding any lock
ServerMetrics snap = reg.snapshot();
```

`pollSystemMetrics()` is called by `SystemMetricsPoller` on a background thread. It reads `/proc/meminfo` and `/proc/stat` (Linux) and updates `used_memory_bytes`, `available_memory_bytes`, `cpu_utilization_pct`, and `last_update_ns`.

### RAII Timers

Each timer is scoped to the call site it measures. Nothing needs to be done after construction — the destructor handles all registry updates. All timers are non-copyable and non-movable.

#### QueryTimer
Placed at the top of `QueryExecutor::execute()` and `executeStreaming()`.

```cpp
metrics::QueryTimer timer;  // constructor: increments active_query_count
// ... query execution ...
// destructor: decrements active_query_count, updates avg/peak/last latency,
//             increments total_queries_executed

// On exception path before destructor:
timer.markFailed();  // destructor increments total_queries_failed instead
```

#### HEOpCounter
Placed in `ComparisonEvaluator::evaluateOpOnDiff()` after the operator type is known.

```cpp
metrics::HEOpCounter counter(12, 8, 5);  // (mult_count, add_count, depth)
// destructor: updates total_he_multiplications, total_he_additions,
//             avg_he_ops_per_query, avg/last multiplicative depth
```

Estimated HE operation counts per comparison operator:

| Operator | Est. Mults | Est. Adds | Est. Depth | Notes |
|---|---|---|---|---|
| EQ | 8 | 2 | 4 | Exponentiation by squaring for p−1 |
| NEQ | 8 | 1 | 4 | Same as EQ without the +1 |
| LT | 12 | 8 | 5 | Paterson-Stockmeyer polynomial |
| GT | 12 | 8 | 5 | LT evaluated on negated diff |
| LTE | 20 | 11 | 5 | LT + EQ combined |
| GTE | 20 | 11 | 5 | GT + EQ combined |

#### FilterTimer
Placed at the top of `FilterOperator::next()`.

```cpp
metrics::FilterTimer timer;
// destructor: updates avg_filter_eval_ms, last_filter_eval_ms,
//             increments total_predicates_evaluated
```

#### StorageTimer
Placed in `TableScanOperator::next()` after `nextBatch()` returns successfully.

```cpp
metrics::StorageTimer timer(storage_batch->row_count);
// row_count * 256 bytes used as an I/O size estimate
// destructor: updates avg/last batch_load_ms, total_bytes_read,
//             increments total_batches_loaded
```

#### SystemMetricsPoller
Started once in `main.cpp`, stopped on shutdown.

```cpp
metrics::SystemMetricsPoller poller(std::chrono::seconds(5));
poller.start();
// ... server runs ...
poller.stop();  // also called automatically by the destructor
```

---

## 5. Client-Side Integration

The server is fully operational. No client changes are required for the server to work correctly — the `DefaultHandoffPolicy` always routes to the server and `execution_location` in the response can be safely ignored. The two steps below are needed only to make the handoff mechanism actually useful.

### Step 1 — Populate ClientHints (improves decision quality)

`ClientHints` needs to be populated before the request is sent. The right place is wherever `ExecuteQuery` is assembled, in the client's request-encoding path.

**File to modify:** the component that builds and sends `ExecuteQuery` — currently the `Client` class or a helper used by it.

```cpp
#include <thread>
#include <sys/sysinfo.h>  // Linux

protocol::ClientHints collectClientHints() {
    protocol::ClientHints hints;

    hints.set_available_threads(std::thread::hardware_concurrency());

    struct sysinfo si;
    if (sysinfo(&si) == 0) {
        hints.set_available_memory_bytes(
            static_cast<uint64_t>(si.freeram) * si.mem_unit);
    }

    // CPU utilization requires two /proc/stat samples with a sleep between them.
    // hints.set_cpu_utilization_pct(sampleCpuUtilization());

    return hints;
}

// When building the ExecuteQuery message:
*request.mutable_client_hints() = collectClientHints();
```

The server's `HandoffContextBuilder::withClientHints()` reads these three fields directly into `HandoffContext`. Zero values are treated as "unknown" — policies should handle them conservatively (i.e., assume the client is not capable enough to run locally).

### Step 2 — React to execution_location in QueryResponse (required for true delegation)

After receiving a streaming response batch, the client must check `execution_location`.

**File to modify:** wherever `QueryResponse` batches are consumed after the gRPC stream — the result layer that feeds into `ResultDecryptor`.

```cpp
void handleResponseBatch(protocol::QueryResponse const& batch) {

    if (batch.execution_location() == protocol::EXECUTION_LOCATION_CLIENT) {
        // Server delegated FHE evaluation to us.
        // The result contains raw encrypted column data without FHE ops applied.
        executeLocally(batch);
        return;
    }

    // Normal path: server executed FHE, just decrypt.
    decryptAndDisplay(batch);
}

void executeLocally(protocol::QueryResponse const& batch) {
    // 1. Extract ciphertexts from batch.result().columns()
    // 2. Reconstruct the WHERE predicate from the original AST
    //    (the client still has this from when it built the request)
    // 3. Evaluate FHE comparison operations using the client's crypto context
    // 4. Apply the mask to filter rows
    // 5. Return results in the same format as server-executed queries
    throw std::runtime_error("Client-side FHE execution not yet implemented");
}
```

### What the Server Does Today on a Client Delegation Decision

`handleClientSideExecution()` in `ExecuteQueryReceiver.cpp` currently runs the full FHE pipeline on the server anyway and sets `execution_location = EXECUTION_LOCATION_CLIENT` in the response. This means:

- The server signals delegation intent via the response field
- The client receives correct results regardless of whether it reads the field
- No behavior changes until the client implements `executeLocally()`

This was intentional — it lets the signaling path be tested end-to-end (which the `handoff_logging_tests` test does) before the client-side FHE evaluation path is written.

---

## 6. Extending the System

### Writing a Custom HandoffPolicy

Inherit from `HandoffPolicy`, implement `evaluate()`. The logging hooks (`onDecisionRequested`, `onDecisionMade`) run automatically before and after your call — no need to add them yourself.

```cpp
#include <hegadb/server/handoff/HandoffPolicy.h>

class MyHandoffPolicy : public hegadb::server::handoff::HandoffPolicy {
protected:
    HandoffDecision evaluate(HandoffContext const& ctx) const override {

        bool server_overloaded =
            ctx.server_metrics.cpu_utilization_pct > 70.0 ||
            ctx.server_metrics.active_query_count  > 50;

        bool client_capable =
            ctx.client_available_memory_bytes > 4ULL * 1024 * 1024 * 1024 &&
            ctx.client_cpu_utilization_pct    < 40.0;

        bool query_simple =
            ctx.predicate_depth <= 2  &&
            ctx.num_predicates  <= 3  &&
            !ctx.has_join;

        if (server_overloaded && client_capable && query_simple) {
            return HandoffDecision::ExecuteOnClient;
        }
        return HandoffDecision::ExecuteOnServer;
    }
};
```

Activate with a one-line change in `main.cpp`:

```cpp
// Before:
auto policy = std::make_unique<handoff::DefaultHandoffPolicy>();

// After:
auto policy = std::make_unique<MyHandoffPolicy>();
```

No other file needs to change.

### Adding a New Metric Field

1. Add the field to `server/include/hegadb/server/metrics/ServerMetrics.h`.
2. Update it in the appropriate RAII timer destructor (in `MetricsUpdater.cpp`), or call `registry.update()` directly at the relevant code site.
3. The new field is automatically included in every `snapshot()` call and immediately visible to any `HandoffPolicy`.

### Adding a New Component Logger

Call `ComponentLogger::get()` with any name. The logger is created on first use — no registration step is needed.

```cpp
auto logger = metrics::ComponentLogger::get("planner");
logger->info("Planning query for table: {}", table_name);
```

### Adding Fields to ClientHints

1. Add the field to the `ClientHints` message in `protocol/proto/query.proto`.
2. Add the corresponding field to `HandoffContext` in `server/include/hegadb/server/handoff/HandoffContext.h`.
3. Read the new field in `HandoffContextBuilder::withClientHints()` (`server/src/handoff/HandoffContextBuilder.cpp`).
4. Use the new field in your `HandoffPolicy::evaluate()`.

The server stays backward compatible — old clients that do not send the new field produce a zero/false/empty value, which policies must handle gracefully.
