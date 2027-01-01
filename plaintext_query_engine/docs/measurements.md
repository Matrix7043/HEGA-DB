# Measurements

How fast the plaintext hash join is, and **γ** for the cost model (report
Table 6.3).

## γ

γ is the time the engine needs per input row of a join:

```
γ = seconds / (build rows + probe rows)          throughput = 1 / γ
```

| Rows per table | Input rows | Seconds | Rows per second | **γ (s/row)** | Range of γ over 5 runs |
| ---: | ---: | ---: | ---: | ---: | --- |
| 1,000 | 2,000 | 0.000796 | 2.51 million | **3.98 × 10⁻⁷** | 3.92 – 4.02 |
| 10,000 | 20,000 | 0.00999 | 2.00 million | **5.00 × 10⁻⁷** | 4.65 – 5.16 |
| 100,000 | 200,000 | 0.123 | 1.63 million | **6.14 × 10⁻⁷** | 5.89 – 6.48 |
| 1,000,000 | 2,000,000 | 1.46 | 1.37 million | **7.30 × 10⁻⁷** | 6.95 – 7.39 |

Each value is the median of 5 runs of the program, and each of those reports the
best of 5 joins.

**γ isn't a constant.** It grows by a factor of 1.8 from a thousand rows to a
million. The likely reason is the processor's cache (4 MiB here): a small hash
table fits, a large one doesn't. That wasn't examined further.

**Which one to use:** the row closest to the table size in your model. If the
model needs a single number, take **7.3 × 10⁻⁷ s/row**. It's the largest, so the
model doesn't promise too much for tables of up to a million rows.

## What is measured

- `users (id, name)` joined with `orders (id, user_id, amount)` on
  `users.id = orders.user_id`. Both tables have n rows, and the result has n rows:
  every order has exactly one user.
- The time covers the whole `execute()`: reading both tables, building the hash
  table, looking up, and **copying the result** into a table with all 5 columns.
- Not in the time: creating the tables, decryption, gRPC.

So γ depends on the query as well. More or wider columns, or more than one match
per row, make it larger.

## Through the service

γ covers the engine only. A query through the service also has to be turned into
messages, sent, and turned back, which takes longer than the join:

| Rows per table | Client waits | Per input row |
| ---: | ---: | ---: |
| 1,000 | 0.0050 s | 2.5 × 10⁻⁶ s |
| 10,000 | 0.038 s | 1.9 × 10⁻⁶ s |
| 100,000 | 0.33 s | 1.6 × 10⁻⁶ s |

**That's roughly 3 to 6 times γ.** A cost model for queries that go through the service
needs its own term for the transport.

These numbers are only for orientation: one run with 5 calls per size (the median
is shown), client and service on the same machine, and a slightly different query
(`orders` without `amount`). The program for it was temporary and isn't in the
repository.

## Machine

| | |
| --- | --- |
| Date | 2027-01-01 |
| Code | `bf94127`, branch `feature/plaintext-query-engine/engine` |
| Processor | AMD Ryzen 5 5500U, a laptop processor; 5 virtual CPUs for WSL2 |
| System | Arch Linux on WSL2, kernel 6.18.33.2 |
| Compiler | GCC 16.2.1, `CMAKE_BUILD_TYPE=Release` |

The join uses one thread. On another machine, measure again before you compare.
The encrypted side of the cost model should come from the same machine.

## Measure again

```bash
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DPQE_BUILD_BENCH=ON -DHEGADB_BUILD_CATALOG=OFF -DHEGADB_BUILD_SERVER=OFF -DHEGADB_BUILD_CLIENT=OFF -DHEGADB_BUILD_TESTS=OFF
```

```bash
cmake --build build-release --target pqe_join_bench -j 4
```

```bash
for i in 1 2 3 4 5; do ./build-release/plaintext_query_engine/pqe_join_bench; done
```

About 10 seconds per run. Close other programs first. The tables come from a
fixed seed, so every run joins the same rows. For each size, take the median of
the five `gamma` values.

If it prints `warning: assertions are on`, it isn't a Release build, and the
numbers mean nothing.
