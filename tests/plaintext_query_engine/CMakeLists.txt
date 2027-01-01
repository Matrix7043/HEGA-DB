# ============================================================
# Plaintext Query Engine Tests
#
# One executable, pqe_tests. Each step adds its *_test.cpp file to the list.
# gtest_discover_tests registers every TEST as its own CTest entry, so you can
# run just this module with:  ctest --test-dir build -R <SuiteName>
# ============================================================

# The top-level CMakeLists.txt adds -w (suppress ALL warnings) to every
# directory. -w overrides -Werror, so remove it here; otherwise the strict
# flags below would be silently ignored. Only this directory is affected.
get_directory_property(pqe_test_dir_opts COMPILE_OPTIONS)
list(REMOVE_ITEM pqe_test_dir_opts -w)
set_directory_properties(PROPERTIES COMPILE_OPTIONS "${pqe_test_dir_opts}")

add_executable(pqe_tests
    version_test.cpp
    value_test.cpp
    status_test.cpp
    result_test.cpp
    schema_test.cpp
    column_test.cpp
    table_test.cpp
    mask_test.cpp
    fixtures_test.cpp
    expr_test.cpp
    evaluate_test.cpp
    operator_test.cpp
    scan_test.cpp
    filter_test.cpp
    projection_test.cpp
    execute_test.cpp
    hash_join_test.cpp
    plan_cleanup_test.cpp
    null_test.cpp
    plan_test.cpp
    request_context_test.cpp
    memory_budget_test.cpp
    deadline_test.cpp
    concurrency_gate_test.cpp
    execution_limits_test.cpp
    metrics_test.cpp
)

target_link_libraries(pqe_tests
    PRIVATE
        hegadb_plaintext_query_engine
        GTest::gtest_main
        hegadb_warnings
)

# hegadb_warnings (top-level CMakeLists.txt) gives -Wall -Wextra -Wpedantic.
# The engine also builds with -Wconversion -Werror, so its tests do too.
target_compile_options(pqe_tests
    PRIVATE
        -Wconversion
        -Werror
)

# include(GoogleTest) and find_package(GTest) are already done by the parent
# tests/CMakeLists.txt, so GTest::gtest_main and gtest_discover_tests are
# available here.
# A deadlock in the gate or the budget (step 12) must fail, not hang.
gtest_discover_tests(pqe_tests PROPERTIES TIMEOUT 60)

# ============================================================
# Service and transport tests (step 10)
#
# A second executable: these need gRPC and protobuf, and pqe_tests must keep
# proving that the engine core builds without them.
# ============================================================

add_executable(pqe_service_tests
    engine_transport_test.cpp
    request_mapper_test.cpp
    service_config_test.cpp
    engine_service_test.cpp
    logging_test.cpp
    service_limits_test.cpp
    service_metrics_test.cpp
    tsan_suppressions.cpp
)

target_link_libraries(pqe_service_tests
    PRIVATE
        hegadb_plaintext_query_engine_service
        hegadb_engine_server_transport
        hegadb_engine_client_transport
        hegadb_grpc_stub # gRPC itself: service_metrics_test.cpp calls the health service
        hegadb_logging
        GTest::gtest_main
        hegadb_warnings
)

target_compile_options(pqe_service_tests
    PRIVATE
        -Wconversion
        -Werror
)

# logging_test.cpp reads the sources, to check who writes logs.
target_compile_definitions(pqe_service_tests
    PRIVATE
        HEGADB_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)

# A server that never shuts down would hang its test, so give each a limit.
gtest_discover_tests(pqe_service_tests PROPERTIES TIMEOUT 60)
