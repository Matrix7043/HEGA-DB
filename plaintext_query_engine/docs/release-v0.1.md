# Release v0.1

The first complete version of the plaintext query engine: built on its own,
tested, measured and documented. Nothing in HEGA-DB calls it yet. That's the work
for January.

| | |
| --- | --- |
| Version | `0.1.0` |
| Tag | `v0.1-plaintext-engine`, set on the merge into `feature/plaintext-query-engine/engine` |
| Date | 2027-01-01 |
| Work | 2026-12-06 to 2027-01-01, 14 steps |

## What it can do

- **Queries:** keep rows by a decrypted mask, join two tables on equal columns,
  choose columns. Integer, Float, String, Boolean and NULL.
- **As a library:** `execute(plan)`, or `executeStreaming` in batches.
- **As a service:** over gRPC, with results streamed in batches and a client
  library.
- **Protection:** limits on rows, bytes, time, memory and queries at once. Too much
  work is refused, and other queries go on.
- **Operation:** settings by flag or environment variable, logs without patient
  data, metrics, a health check.

## Test results

Measured on 2027-01-01 with version 0.1.0 (GCC 16.2.1, Arch Linux on WSL2).

| Build | Engine | Service and transport | Sanitizer reports |
| --- | --- | --- | --- |
| Normal | 425 of 425 | 135 of 135 | – |
| Address and undefined behaviour | 425 of 425 | 135 of 135 | 0 |
| Thread | 425 of 425 | 135 of 135 | 0, with the exceptions below |

**Exceptions for the thread sanitizer:** the system's gRPC and spdlog are compiled
without it, and it takes their correct code for races. Reports that involve them
are hidden (`tests/plaintext_query_engine/tsan_suppressions.cpp`). Races in our
handler are looked for by tests that call it without gRPC.

**The rest of HEGA-DB** (client, server, catalog, crypto, built from a fresh clone
without the sanitizers): 141 of 143 passed. Neither failure comes from the engine,
which changes nothing in `server/`, `client/` or `crypto/`:

| Test | What is known |
| --- | --- |
| `InsertEncoderTest.StatementCarriesNoPlaintext` | fails every time so far. Already in [baseline 2](baseline.md#failing-tests-1) |
| `JoinQueryTest.JoinWherePreservesAllJoinMatches` | fails **sometimes**: of two runs of the same program at the same time, one passed and the other got values like `10914` where 0 or 1 is expected. Both baselines had the same kind of failure in other tests of this suite |

## Speed

| | |
| --- | --- |
| γ, join of two tables with 1,000,000 rows each | **7.3 × 10⁻⁷ s per input row** |
| γ, with 1,000 rows each | 4.0 × 10⁻⁷ s per input row |

All sizes, the method and the machine: [measurements.md](measurements.md).

## Known limits

**Queries**

- Two tables at most, inner joins on equal values only. No self-join.
- No `IS NULL`, sorting, grouping or aggregates.
- A request can't carry a `WHERE` condition, only masks. (The library can evaluate
  conditions, which is meant for tests.)
- A request is at most 64 MiB.

**Operation**

- **No encryption and no login** on the connection. Use it on one machine only.
- Prometheus can't read the metrics directly. See the
  [runbook](runbook.md#metrics).
- Stopping the service interrupts running queries.

## What January builds on

Open points known from building the engine:

| Point | Why it needs a decision |
| --- | --- |
| **Shape of the join mask** | The server makes one flag per **pair** of rows, because its filter runs after the join. The engine expects one flag per row of **each table**. One side has to change |
| **Wrong masks from the encrypted join** | See the test results: the server's join sometimes gives random values instead of 0 and 1. The engine keeps a row for **every** value that isn't 0, so it would return wrong rows without an error. Fix the join first, or check the masks for 0 and 1 before sending them |
| **Conditions over two tables** | `users.age > 30 OR orders.amount > 100`, or a comparison of two columns, can't be expressed with one mask per table |
| **Who decrypts and calls the engine** | That code must turn decrypted results into an `EngineRequest`, or into a `Plan` without the service |
| **Encrypted connection** | needed as soon as the two sides are on different machines |
| **Cost model** | γ doesn't include the transport, which takes [longer than the join](measurements.md#through-the-service) |

Start with [the contract](interface.md#the-engine-as-a-service) and the
[client example](../README.md#call-it).
