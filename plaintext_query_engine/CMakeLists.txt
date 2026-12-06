get_directory_property(dir_opts COMPILE_OPTIONS)
list(REMOVE_ITEM dir_opts -w)
set_directory_properties(PROPERTIES COMPILE_OPTIONS "${dir_opts}")

add_library(hegadb_plaintext_query_engine
  src/Version.cpp
)

target_include_directories(hegadb_plaintext_query_engine
  PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/include
)

find_package(GTest CONFIG REQUIRED)
add_executable(pqe_tests tests/version_test.cpp)
target_link_libraries(pqe_tests
  PRIVATE
    hegadb_plaintext_query_engine
    GTest::gtest_main
)
target_compile_options(pqe_tests
  PRIVATE
    -Wall
    -Wextra
    -Werror
)
include(GoogleTest)
gtest_discover_tests(pqe_tests)
