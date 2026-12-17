get_directory_property(dir_opts COMPILE_OPTIONS)
list(REMOVE_ITEM dir_opts -w)
set_directory_properties(PROPERTIES COMPILE_OPTIONS "${dir_opts}")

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
)

target_compile_options(hegadb_plaintext_query_engine
  PRIVATE
    -Wall -Wextra -Wpedantic -Wconversion -Werror
)

target_include_directories(hegadb_plaintext_query_engine
  PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/include
)

# Tests live in the global tests/ tree: see tests/plaintext_query_engine/.
