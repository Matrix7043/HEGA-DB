# Runbook: plaintext query engine service

For whoever runs the service. You don't need to know the code. Run all commands
from the root of the repository, after the
[Release build](../README.md#build).

## At a glance

| | |
| --- | --- |
| Program | `build-release/plaintext_query_engine/plaintext_query_engine_microservice` |
| Listens on | `127.0.0.1:50053` (gRPC over HTTP/2, **not encrypted**) |
| Stores | nothing. Restarting it is always safe for data |
| Needs at run time | no other service: not the catalog, the server or a database |
| Logs to | standard output |
| Memory | up to 1 GiB for queries, plus messages being received (see [Memory](#memory)) |

**Requests contain decrypted data.** Keep the service on the machine that is
allowed to see it. See [Security](#security) before you change the address.

## Start

```bash
./build-release/plaintext_query_engine/plaintext_query_engine_microservice
```

Ready when it says:

```
[info] Plaintext query engine listening on 127.0.0.1:50053
```

If it exits instead, the reason is on the last line, or before the help text. See
[It doesn't start](#it-doesnt-start).

## Check that it's healthy

```bash
printf '\0\0\0\0\0' | curl -sS --http2-prior-knowledge -H 'content-type: application/grpc' -H 'te: trailers' --data-binary @- http://127.0.0.1:50053/grpc.health.v1.Health/Check | od -An -tx1
```

| Output | Meaning |
| --- | --- |
| ends in `08 01` | serving |
| `Failed to connect` | not running, or a different address |

It's the standard gRPC health service, so `grpc_health_probe` and Kubernetes
gRPC probes can ask it too. Healthy means "running and reachable". A busy service
that refuses queries is still healthy: look at the metrics for that.

## Stop and restart

Ctrl+C, or `kill <pid>`. It stops **at once** and doesn't wait for running
queries: their clients get an exception and must send the query again. Nothing is
lost otherwise, apart from the metrics, which start again at 0.

To avoid interrupting anyone, stop sending queries and wait until
`hegadb_engine_memory_bytes_in_use` is 0.

## Settings

Each one is a flag or an environment variable. The flag wins. Changes need a
restart.

| Flag | Environment variable | Default |
| --- | --- | --- |
| `--listen` | `HEGADB_ENGINE_LISTEN` | `127.0.0.1:50053` |
| `--log-level` | `HEGADB_ENGINE_LOG_LEVEL` | `info` |
| `--batch-size` | `HEGADB_ENGINE_BATCH_SIZE` | `1024` rows |
| `--max-input-rows` | `HEGADB_ENGINE_MAX_INPUT_ROWS` | `1000000` per query |
| `--max-input-bytes` | `HEGADB_ENGINE_MAX_INPUT_BYTES` | `268435456` (256 MiB) per query |
| `--max-result-rows` | `HEGADB_ENGINE_MAX_RESULT_ROWS` | `1000000` per query |
| `--max-result-bytes` | `HEGADB_ENGINE_MAX_RESULT_BYTES` | `268435456` (256 MiB) per query |
| `--max-concurrent-queries` | `HEGADB_ENGINE_MAX_CONCURRENT_QUERIES` | `8` |
| `--memory-budget-bytes` | `HEGADB_ENGINE_MEMORY_BUDGET_BYTES` | `1073741824` (1 GiB), all queries together |
| `--query-timeout-ms` | `HEGADB_ENGINE_QUERY_TIMEOUT_MS` | `30000` |

One limit can't be changed: a gRPC message is at most 64 MiB, and a request is
one message. So large tables hit that before `--max-input-bytes`.

### Memory

The budget covers the rows of running queries. Requests still being received come
on top, up to 64 MiB each, and they aren't limited in number. Give the machine the
budget plus 64 MiB for every client that may call at the same time, and some room:
the budget works with estimates.

In a test with 12 heavy queries at once and the default budget of 1 GiB, the
process used 1.02 GiB at its peak.

## Watch it

### Metrics

```bash
printf '\0\0\0\0\0' | curl -sS --http2-prior-knowledge -H 'content-type: application/grpc' -H 'te: trailers' --data-binary @- http://127.0.0.1:50053/hegadb.transport.grpc.PlaintextQueryEngine/GetMetrics | tail -c +9
```

`tail` cuts off the eight bytes that gRPC puts in front. The rest is Prometheus
text, but Prometheus can't fetch it itself, because it doesn't make gRPC calls. Until
there's an adapter, run this by hand or from a script.

| Look at | Worry when |
| --- | --- |
| `hegadb_engine_errors_total{code="Internal"}` | it isn't 0. That's a bug |
| `hegadb_engine_errors_total{code="ResourceExhausted"}` | it grows: [queries are refused](#queries-are-refused) |
| `hegadb_engine_errors_total{code="DeadlineExceeded"}` | it grows: [queries run out of time](#queries-run-out-of-time) |
| `hegadb_engine_memory_bytes_in_use` | it stays near the budget. With no query running it must be 0 |
| `hegadb_engine_query_duration_seconds` | the higher buckets fill faster than before |

`NotFound`, `InvalidArgument`, `TypeMismatch` and `AlreadyExists` are mistakes in
the query, not in the service. Cancelled queries count in
`hegadb_engine_queries_total` but not as errors.

### Logs

One line per event, and every line has the request's ID:

```
[info] request=query-1 event=received tables=2 rows_in=2000
[info] request=query-1 event=finished status=Ok rows_out=1000 batches=1
[info] request=query-1 event=timer duration_ms=1.204
```

Instead of `finished` there can be `failed`, with the code, or `cancelled`, when
the client went away. To follow one query, save the output to a file and search
for its ID:

```bash
grep 'request=query-1 ' engine.log
```

The log never contains data, table or column names, or error messages, because
those could quote patient data. **The client has the message, the log has the
code.** If you need the message, ask whoever sent the query. An ID that isn't 1
to 64 letters, digits, `-`, `_` or `.` appears as `<invalid>`.

## Troubleshooting

### It doesn't start

| It says | Do |
| --- | --- |
| `the engine server can't listen on '…'` | `Address already in use` above it: another program has the port. Find it with `ss -ltnp \| grep 50053`, stop it, or use another `--listen`. Otherwise the address doesn't belong to this machine |
| `unknown flag '…'` | a typing mistake. The help text follows |
| `… needs a value` | write `--flag value`, with a space and not `=` |
| `… must be a whole number of at least 1` | no units: `1073741824`, not `1GB`. The name in front says whether it came from a flag or the environment |

### Clients can't reach it

The client throws `engine call failed (gRPC code 14)`.

1. Run the [health check](#check-that-its-healthy) on the service's own machine.
2. It fails: the service isn't running. Start it.
3. It works: the client uses a different address or port, or is on **another
   machine**. The default address only accepts connections from its own.

With `Stream removed` or `Socket closed` in the message, the service stopped in
the middle of the query. Look for why, then send the query again.

### Queries are refused

`ResourceExhausted`. The client's message says which limit it was:

| Message | Meaning | Do |
| --- | --- | --- |
| `the engine already runs 8 queries, try again later` | too many at once | the client waits and tries again. If it happens all the time, raise `--max-concurrent-queries` and the budget together |
| `the engine's memory budget of … bytes is used up` | all queries together need too much | the same, or send fewer heavy joins at once |
| `the request has … input rows, the limit is …` | too much input | filter earlier, or raise the limit |
| `the result has more than … rows` | usually a join column with many equal values | check the query first. 3,000 rows joined with 3,000 on one equal value give 9,000,000 |

`engine call failed (gRPC code 8)` with `larger than max` is something else: the
request is over 64 MiB. Send fewer rows or columns. No setting changes that.

### Queries run out of time

`DeadlineExceeded`. The sooner of two times counts: the client's own timeout and
`--query-timeout-ms`. The log line `event=timer` shows how long it really ran. If
that's well under `--query-timeout-ms`, it was the client's.

For what's normal, see [measurements.md](measurements.md). If everything is slow,
check that it's a Release build.

### Anything `Internal`

A bug in the engine. Note the request ID, the time and the commit it was built from, keep the log,
and report it. The message `internal error` is fixed text: the real one isn't sent
or logged, because it could contain data.

## Security

- **No encryption and no login.** Whoever can reach the port can send queries and
  read the metrics, and whoever can listen on the network sees decrypted rows.
- That's why the default is `127.0.0.1`. Don't use `0.0.0.0` or a network address
  without an encrypted tunnel in front.
- Logs and metrics contain no patient data. Request IDs are chosen by the client
  and are logged, so they must not contain any.
