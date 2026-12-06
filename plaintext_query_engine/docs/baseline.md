# Baseline — before plaintext_query_engine

The state of HEGA-DB before the plaintext query engine changed anything.
Read this again at every checkpoint: a failure listed here is **not** caused by
the engine.

| | |
| --- | --- |
| Recorded on | 2026-12-06 |
| Commit | `c7212ea` (`origin/development`, "Merge pull request #36 … feature/transport/query-result") |
| Build folder | `build-baseline/` (default options, configured before any engine change) |
| Raw logs | `build-baseline/build.txt`, `build-baseline/ctest.txt` (not committed) |

## Configuration

Default options, no `-D` flags:

| Option | Value |
| --- | --- |
| `HEGADB_BUILD_CATALOG` / `CLIENT` / `SERVER` / `TESTS` | `ON` |
| `HEGADB_ENABLE_CUDA` | `OFF` (CUDA not installed; not needed) |
| `CMAKE_BUILD_TYPE` | *(empty — no optimisation flags)* |

## Build result

**Succeeded.** Every target built (100%), including `hegadb_server_app`,
`hegadb_repl` and `hegadb_setup`. No compiler errors.

Note: the top-level `CMakeLists.txt` uses `add_compile_options(-w)`, so the
existing code compiles with **all warnings suppressed**. "No warnings" in the
existing code means nothing; see guide step 1, section 4.1.

## ctest results

**113 tests: 112 passed, 1 failed, 0 not run.** Total time ≈ 17 min (1031 s).

### Failing tests

- **#78 `JoinQueryTest.JoinWhereEliminatesAllJoinMatches`** (server, `tests/server/join_query_tests.cpp:562`)
  - Expects every slot of the WHERE mask to be `0` (`WHERE grade > 100` is never true).
  - Actual values look like garbage (`14434`, `-10170`, `-28705`, `17308`, …), which suggests a decryption or
    comparison problem in the server's encrypted join path.
  - Seen in one run. It hasn't been re-run, so it's not yet known whether it fails every time or only sometimes.
  - **Not related to the plaintext engine.** The engine doesn't link server or crypto code.

### Slow tests (for planning, not failures)

`QueryTypesTest` (141 s), `LogicalOperationsTest` (151 s), `GrpcTransportE2ETest` (139 s),
`key_serialization_tests` (63 s), `key_persistence_tests` (54 s). While working on the engine, run only
its own tests: `ctest --test-dir build -R <pattern>`.

## Does `hegadb_client_core` link crypto?

**Yes, directly and publicly.**

- `client/CMakeLists.txt` lists `hegadb_crypto` under `PUBLIC` in `target_link_libraries(hegadb_client_core …)`.
- So anything that links `hegadb_client_core` also gets `hegadb_crypto` and OpenFHE
  (`OPENFHEcore`, `OPENFHEpke`, `OPENFHEbinfhe`).
- Confirmed with `cmake --graphviz`: `deps.dot.hegadb_client_core` contains the edge
  `hegadb_client_core -> hegadb_crypto`.
- **Consequence for the engine:** `hegadb_plaintext_query_engine` must **not** link `hegadb_client_core`,
  or the "never crypto" rule breaks. This decides step 8.

The engine's allowed dependencies were checked in the same graph:

| Target | Pulls in crypto or server? |
| --- | --- |
| `hegadb_types` | No (header-only, no dependencies) |
| `hegadb_operations` | No (header-only, no dependencies) |
| `hegadb_logging` | No (spdlog only) |
| `hegadb_catalog_client` | No (transport + types) |

## Toolchain

| Tool / library | Version |
| --- | --- |
| OS | Arch Linux on WSL2 (kernel 6.18.33.2-microsoft-standard-WSL2) |
| Compiler | GCC 16.2.1 (20260810), `/usr/sbin/c++` |
| CMake | 4.4.3 |
| C++ standard | C++20 (`CMAKE_CXX_EXTENSIONS OFF`) |
| GoogleTest | 1.18.0 |
| spdlog | 1.17.0 |
| gRPC | 1.84.0 |
| protobuf | 36.1 |
| ANTLR4 runtime | 4.13.2 |
| OpenFHE | 1.5.1 (`/usr/local/lib/OpenFHE`, built from source, not from pacman) |
| CUDA | not installed (`HEGADB_ENABLE_CUDA=OFF`) |

## Manual checks

- [x] Warnings-as-errors check (guide step 1, section 7): a deliberate unused variable in `version.cpp`
      broke the build, and `-w` was absent from the compile command. Date: 2026-12-06
