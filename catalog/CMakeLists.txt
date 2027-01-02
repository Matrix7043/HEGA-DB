# ============================================================
# Catalog Client Library
#
# Used by the client and (for now) by the server.
# ============================================================

if(HEGADB_BUILD_CLIENT OR HEGADB_BUILD_SERVER)

  add_library(hegadb_catalog_client
    src/db-client/InMemoryCatalog.cpp
    src/db-client/CatalogCache.cpp
    src/CatalogAdapter.cpp
    src/CatalogSnapshot.cpp
    src/TableSchema.cpp
)

  target_include_directories(hegadb_catalog_client
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

  target_link_libraries(hegadb_catalog_client
    PUBLIC
        hegadb_catalog_client_transport
        hegadb_types
    PRIVATE
        hegadb_warnings
)

endif()


# ============================================================
# Catalog Service
# ============================================================

if(HEGADB_BUILD_CATALOG)
find_package(SQLite3 REQUIRED)
add_library(hegadb_catalog_service
  src/service/CatalogManager.cpp
  src/service/CatalogService.cpp
  src/CatalogSnapshot.cpp
  src/TableSchema.cpp
  src/CatalogAdapter.cpp
  src/CatalogPersistence.cpp
  src/service/CatalogEventHub.cpp
  src/SubscribeHandler.cpp
  src/service/SampleTables.cpp
  src/service/ManifestReader.cpp
  src/service/SchemaComparison.cpp
)

target_include_directories(hegadb_catalog_service
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(hegadb_catalog_service
    PUBLIC
        hegadb_catalog_server_transport
        hegadb_types
    PRIVATE
        hegadb_warnings
        SQLite::SQLite3
)

# ============================================================
# Catalog Microservice Executable
# ============================================================

add_executable(catalog_microservice
  src/service/main.cpp
)

target_link_libraries(catalog_microservice
  PRIVATE
    hegadb_catalog_service
)

add_executable(subscribe_cli
  src/service/subscribe_cli.cpp
)

target_link_libraries(subscribe_cli
  PRIVATE
    hegadb_grpc_stub
)

endif()
