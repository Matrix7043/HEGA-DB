find_package(Protobuf CONFIG QUIET)
if(NOT Protobuf_FOUND)
  find_package(Protobuf REQUIRED)
endif()

find_package(gRPC CONFIG REQUIRED)

# ============================================================
# 1. Shared gRPC Stub (Generated Code)
# ============================================================
# Both the client and server need the generated Protobuf/gRPC
# code, so we compile it once here.

set(HEGADB_GRPC_PROTO_FILES
    ${CMAKE_CURRENT_SOURCE_DIR}/src/grpc/proto/service.proto
    ${CMAKE_CURRENT_SOURCE_DIR}/src/grpc/proto/catalog_service.proto
    ${CMAKE_CURRENT_SOURCE_DIR}/src/grpc/proto/engine_service.proto
)

protobuf_generate(
    LANGUAGE cpp
    OUT_VAR HEGADB_GRPC_PROTO_SRCS
    PROTOS ${HEGADB_GRPC_PROTO_FILES}
    IMPORT_DIRS
        ${CMAKE_CURRENT_SOURCE_DIR}/src/grpc/proto
        ${CMAKE_SOURCE_DIR}/protocol/proto
)

set(HEGADB_GRPC_GRPC_SRCS
    ${CMAKE_CURRENT_BINARY_DIR}/service.grpc.pb.cc
    ${CMAKE_CURRENT_BINARY_DIR}/catalog_service.grpc.pb.cc
    ${CMAKE_CURRENT_BINARY_DIR}/engine_service.grpc.pb.cc
)

add_custom_command(
    OUTPUT ${HEGADB_GRPC_GRPC_SRCS}
    COMMAND protobuf::protoc
        "--grpc_out=${CMAKE_CURRENT_BINARY_DIR}"
        "--plugin=protoc-gen-grpc=$<TARGET_FILE:gRPC::grpc_cpp_plugin>"
        "-I${CMAKE_CURRENT_SOURCE_DIR}/src/grpc/proto"
        "-I${CMAKE_SOURCE_DIR}/protocol/proto"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/grpc/proto/service.proto"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/grpc/proto/catalog_service.proto"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/grpc/proto/engine_service.proto"
    DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/grpc/proto/service.proto"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/grpc/proto/catalog_service.proto"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/grpc/proto/engine_service.proto"
        gRPC::grpc_cpp_plugin
)

add_library(hegadb_grpc_stub
    ${HEGADB_GRPC_PROTO_SRCS}
    ${HEGADB_GRPC_GRPC_SRCS}
)

target_include_directories(hegadb_grpc_stub PUBLIC ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(hegadb_grpc_stub
    PUBLIC
        hegadb_protocol
        protobuf::libprotobuf
        gRPC::grpc++
)

# ============================================================
# Catalog Client Transport
#
# Used by the client and the server (through hegadb_catalog_client).
# ============================================================

if(HEGADB_BUILD_CLIENT OR HEGADB_BUILD_SERVER)

  add_library(hegadb_catalog_client_transport
    src/grpc/GrpcCatalogClient.cpp
    src/CatalogClientTransportFactory.cpp
)

  target_include_directories(hegadb_catalog_client_transport
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

  target_link_libraries(hegadb_catalog_client_transport
    PUBLIC
        hegadb_grpc_stub
    PRIVATE
        hegadb_warnings
)

endif()

# ============================================================
# Catalog Mutation Client Transport
# ============================================================

if(HEGADB_BUILD_SERVER OR HEGADB_BUILD_CLIENT)

  add_library(hegadb_catalog_mutation_client_transport
    src/grpc/GrpcCatalogMutationClient.cpp
    src/CatalogMutationClientTransportFactory.cpp
)

  target_include_directories(hegadb_catalog_mutation_client_transport
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

  target_link_libraries(hegadb_catalog_mutation_client_transport
    PUBLIC
        hegadb_grpc_stub
    PRIVATE
        hegadb_warnings
)

endif()

# ============================================================
# Catalog Transport Types
# ============================================================


add_library(hegadb_catalog_transport_types INTERFACE)
target_include_directories(hegadb_catalog_transport_types
    INTERFACE
      ${CMAKE_CURRENT_SOURCE_DIR}/include/hegadb/transport/types
)


# ============================================================
# Catalog Server Transport
#
# Only needed by the catalog service.
# ============================================================

if(HEGADB_BUILD_CATALOG)

  add_library(hegadb_catalog_server_transport
    src/grpc/CatalogServiceImpl.cpp
    src/grpc/GrpcCatalogServer.cpp
    src/CatalogServerTransportFactory.cpp
)

  target_include_directories(hegadb_catalog_server_transport
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

  target_link_libraries(hegadb_catalog_server_transport
    PUBLIC
        hegadb_grpc_stub
    PRIVATE
        hegadb_warnings
)

endif()

# ============================================================
# 2. Client Transport Library
# ============================================================
# Contains the ClientTransport interface, the GrpcClient implementation,
# and the ClientTransportFactory.

if(HEGADB_BUILD_CLIENT)

  add_library(hegadb_client_transport
    src/grpc/GrpcClient.cpp
    src/ClientTransportFactory.cpp
)

  target_include_directories(hegadb_client_transport
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

  target_link_libraries(hegadb_client_transport
    PUBLIC
        hegadb_grpc_stub
    PRIVATE
        hegadb_warnings
)

endif()


# ============================================================
# 3. Server Transport Library
# ============================================================
# Contains the ServerTransport interface, the GrpcServer implementation,
# the ServiceImpl, and the ServerTransportFactory.

if(HEGADB_BUILD_SERVER)

  add_library(hegadb_server_transport
    src/grpc/GrpcServer.cpp
    src/grpc/HEGADBServiceImpl.cpp
    src/ServerTransportFactory.cpp
)

  target_include_directories(hegadb_server_transport
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

  target_link_libraries(hegadb_server_transport
    PUBLIC
        hegadb_grpc_stub
    PRIVATE
        hegadb_warnings
)

endif()

# ============================================================
# Engine Transport Types
#
# Plain structs and interfaces: no protobuf, no gRPC.
# ============================================================

add_library(hegadb_engine_transport_types INTERFACE)

target_include_directories(hegadb_engine_transport_types
    INTERFACE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

# Defined by plaintext_query_engine/; adds flags only with PQE_SANITIZE.
if(TARGET hegadb_engine_sanitizer)
  target_link_libraries(hegadb_engine_transport_types INTERFACE hegadb_engine_sanitizer)
endif()

# ============================================================
# Engine gRPC Transport
#
# protobuf and gRPC are linked PRIVATE: they stay inside these libraries.
# ============================================================

if(HEGADB_BUILD_PLAINTEXT_QUERY_ENGINE)

  # Wire messages <-> transport structs, shared by the server and the client.
  add_library(hegadb_engine_proto_conversion
    src/grpc/EngineProtoConversion.cpp
)

  target_link_libraries(hegadb_engine_proto_conversion
    PUBLIC
        hegadb_engine_transport_types
        hegadb_grpc_stub
    PRIVATE
        hegadb_warnings
)

  # Used by the engine service.
  add_library(hegadb_engine_server_transport
    src/grpc/EngineServiceImpl.cpp
    src/grpc/GrpcEngineServer.cpp
    src/EngineServerTransportFactory.cpp
)

  target_link_libraries(hegadb_engine_server_transport
    PUBLIC
        hegadb_engine_transport_types
    PRIVATE
        hegadb_engine_proto_conversion
        hegadb_warnings
)

  # Used by whoever sends queries to the engine service.
  add_library(hegadb_engine_client_transport
    src/grpc/GrpcEngineClient.cpp
    src/EngineClientTransportFactory.cpp
)

  target_link_libraries(hegadb_engine_client_transport
    PUBLIC
        hegadb_engine_transport_types
    PRIVATE
        hegadb_engine_proto_conversion
        hegadb_warnings
)

endif()
