find_package(Protobuf CONFIG QUIET)

# If not found
# fall back to CMake's generic Module Mode (For Fedora/older systems)

if(NOT Protobuf_FOUND)
  find_package(Protobuf REQUIRED)
endif()

set(HEGADB_PROTOCOL_PROTO_FILES
    ${CMAKE_CURRENT_SOURCE_DIR}/proto/common.proto
    ${CMAKE_CURRENT_SOURCE_DIR}/proto/response.proto
    ${CMAKE_CURRENT_SOURCE_DIR}/proto/query.proto
    ${CMAKE_CURRENT_SOURCE_DIR}/proto/catalog.proto
    ${CMAKE_CURRENT_SOURCE_DIR}/proto/engine.proto
)

protobuf_generate(
    LANGUAGE cpp
    OUT_VAR HEGADB_PROTOCOL_PROTO_SRCS
    IMPORT_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/proto
    PROTOS ${HEGADB_PROTOCOL_PROTO_FILES}
)

add_library(hegadb_protocol
    ${HEGADB_PROTOCOL_PROTO_SRCS}
)

target_link_libraries(hegadb_protocol
    PUBLIC
        protobuf::libprotobuf
    PRIVATE
        hegadb_warnings
)

target_include_directories(hegadb_protocol
    PUBLIC
        ${CMAKE_CURRENT_BINARY_DIR}
)
