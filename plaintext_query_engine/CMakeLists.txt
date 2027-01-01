# The top-level CMakeLists.txt adds -w (suppress ALL warnings) to every
# directory, which would silence the flags below. Remove it here.
get_directory_property(dir_opts COMPILE_OPTIONS)
list(REMOVE_ITEM dir_opts -w)
set_directory_properties(PROPERTIES COMPILE_OPTIONS "${dir_opts}")

# Debug builds that catch memory and threading bugs. Each needs its own build
# directory, because every object file must be built with the same flags:
#   cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=Debug -DPQE_SANITIZE=address
#   cmake -S . -B build-tsan -DCMAKE_BUILD_TYPE=Debug -DPQE_SANITIZE=thread
set(PQE_SANITIZE "" CACHE STRING "Sanitizer for the engine: empty, address (with undefined) or thread")
set_property(CACHE PQE_SANITIZE PROPERTY STRINGS "" address thread)

add_library(hegadb_engine_sanitizer INTERFACE)
if(PQE_SANITIZE STREQUAL "address")
  set(pqe_sanitizer_flags -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
elseif(PQE_SANITIZE STREQUAL "thread")
  set(pqe_sanitizer_flags -fsanitize=thread -fno-omit-frame-pointer)
elseif(NOT PQE_SANITIZE STREQUAL "")
  message(FATAL_ERROR "PQE_SANITIZE must be empty, address or thread, not '${PQE_SANITIZE}'")
endif()
target_compile_options(hegadb_engine_sanitizer INTERFACE ${pqe_sanitizer_flags})
target_link_options(hegadb_engine_sanitizer INTERFACE ${pqe_sanitizer_flags})

add_library(hegadb_plaintext_query_engine
  src/Version.cpp
  src/Value.cpp
  src/Status.cpp
  src/Schema.cpp
  src/Column.cpp
  src/Table.cpp
  src/Expr.cpp
  src/Evaluate.cpp
  src/ScanOperator.cpp
  src/FilterOperator.cpp
  src/ProjectionOperator.cpp
  src/HashJoinOperator.cpp
  src/Execute.cpp
  src/PlanValidator.cpp
  src/PlanBuilder.cpp
  src/Engine.cpp
  src/RequestContext.cpp
  src/Deadline.cpp
  src/MemoryBudget.cpp
  src/ConcurrencyGate.cpp
  src/Metrics.cpp
)

# hegadb_warnings (top-level CMakeLists.txt) gives -Wall -Wextra -Wpedantic.
# The engine adds -Wconversion -Werror on top.
target_link_libraries(hegadb_plaintext_query_engine
  PUBLIC hegadb_engine_sanitizer # PUBLIC: whoever links the engine needs it too
  PRIVATE hegadb_warnings
)
target_compile_options(hegadb_plaintext_query_engine
  PRIVATE
    -Wconversion -Werror
)

target_include_directories(hegadb_plaintext_query_engine
  PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/include
)

# Tests live in the global tests/ tree: see tests/plaintext_query_engine/.

# Benchmarks: off by default, never registered with ctest (a measurement, not
# a pass/fail test). Build them in Release:
#   cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DPQE_BUILD_BENCH=ON
option(PQE_BUILD_BENCH "Build the plaintext query engine benchmarks" OFF)
if(PQE_BUILD_BENCH)
  add_executable(pqe_join_bench bench/join_bench.cpp)
  target_link_libraries(pqe_join_bench PRIVATE hegadb_plaintext_query_engine hegadb_warnings)
  target_compile_options(pqe_join_bench PRIVATE -Wconversion -Werror)
endif()

# ============================================================
# Engine service: connects the transport to the engine core. The core above
# links nothing from here.
# ============================================================

add_library(hegadb_plaintext_query_engine_service
  service/Config.cpp
  service/RequestMapper.cpp
  service/EngineService.cpp
  service/LogEvents.cpp
  service/ScopedTimer.cpp
)

target_include_directories(hegadb_plaintext_query_engine_service
  PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/service/include
)

target_link_libraries(hegadb_plaintext_query_engine_service
  PUBLIC
    hegadb_plaintext_query_engine
    hegadb_engine_transport_types
  PRIVATE
    hegadb_logging
    hegadb_warnings
)

target_compile_options(hegadb_plaintext_query_engine_service
  PRIVATE
    -Wconversion -Werror
)

add_executable(plaintext_query_engine_microservice
  service/main.cpp
)

target_link_libraries(plaintext_query_engine_microservice
  PRIVATE
    hegadb_plaintext_query_engine_service
    hegadb_engine_server_transport
    hegadb_logging
    hegadb_warnings
)

target_compile_options(plaintext_query_engine_microservice
  PRIVATE
    -Wconversion -Werror
)
