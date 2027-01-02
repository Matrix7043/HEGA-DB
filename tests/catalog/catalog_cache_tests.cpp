#include "hegadb/catalog/db-client/CatalogCache.h"

#include "hegadb/transport/CatalogClientTransport.h"
#include "hegadb/transport/types/CatalogTypes.h"

#include <cassert>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <unordered_map>

namespace{

using hegadb::catalog::CatalogCache;
using hegadb::transport::CatalogClientTransport;
using hegadb::transport::CatalogDescription;
using hegadb::transport::CatalogTable;

class FakeCatalogClient final
    : public CatalogClientTransport {
public:
    CatalogDescription remote_catalog;

    int version_requests = 0;
    int catalog_requests = 0;

    hegadb::transport::CatalogVersion getCatalogVersion() override
    {
        ++version_requests;
        return remote_catalog.version;
    }

    std::optional<
        hegadb::transport::CatalogTable>
    getTable(std::string const& table_name) override
    {
        for (auto const& table : remote_catalog.tables) {
            if (table.name == table_name) {
                return table;
            }
        }

        return std::nullopt;
    }

    CatalogDescription getCatalog() override
    {
        ++catalog_requests;
        return remote_catalog;
    }
    
    void subscribe(
        std::function<bool(hegadb::transport::CatalogEvent const&)>,
        std::stop_token) override{}
};

CatalogDescription makeCatalog(
    std::uint64_t version,
    std::string table_name)
{
    CatalogDescription description;

    description.version = version;

    description.tables = {
        CatalogTable {
            .name = std::move(table_name),
            .columns = { } }
    };

    return description;
}

void testInitialLoad()
{
    FakeCatalogClient client;

    client.remote_catalog = makeCatalog(1, "users");

    CatalogCache cache(client);

    cache.initialize();

    assert(cache.catalog().version() == 1);
    assert(cache.catalog().findTable("users") != nullptr);

    assert(client.catalog_requests == 1);

    std::cout << "[PASS] Initial catalog load\n";
}

void testNoRefreshWhenVersionMatches()
{
    FakeCatalogClient client;

    client.remote_catalog = makeCatalog(1, "users");

    CatalogCache cache(client);

    cache.initialize();

    int catalog_requests_before = client.catalog_requests;

    bool refreshed = cache.refreshIfNeeded();

    assert(!refreshed);

    assert(cache.catalog().version() == 1);

    assert(client.catalog_requests == catalog_requests_before);

    std::cout << "[PASS] No refresh when version matches\n";
}

void testRefreshWhenVersionChanges()
{
    FakeCatalogClient client;

    client.remote_catalog = makeCatalog(1, "users");

    CatalogCache cache(client);

    cache.initialize();

    client.remote_catalog = makeCatalog(2, "customers");

    bool refreshed = cache.refreshIfNeeded();

    assert(refreshed);

    assert(cache.catalog().version() == 2);

    assert(
        cache.catalog().findTable("customers") != nullptr);

    assert(
        cache.catalog().findTable("users") == nullptr);

    std::cout << "[PASS] Refresh when version changes\n";
}

void testSecondRefreshNotNeeded()
{
    FakeCatalogClient client;

    client.remote_catalog = makeCatalog(1, "users");

    CatalogCache cache(client);

    cache.initialize();

    client.remote_catalog = makeCatalog(2, "customers");

    bool first_refresh = cache.refreshIfNeeded();

    assert(first_refresh);

    int catalog_requests = client.catalog_requests;

    bool second_refresh = cache.refreshIfNeeded();

    assert(!second_refresh);

    assert(client.catalog_requests == catalog_requests);

    std::cout << "[PASS] Second refresh not needed\n";
}

// Run under AddressSanitizer: a held table must outlive the snapshot it came from.
void testHeldTableSurvivesSnapshotChanges()
{
    using hegadb::catalog::CatalogSnapshot;
    using hegadb::catalog::InMemoryCatalog;
    using hegadb::catalog::TableSchema;

    auto makeSnapshot = [](std::uint64_t version) {
        std::unordered_map<std::string, TableSchema> tables;
        tables.emplace("users", TableSchema("users", { }));
        return std::make_shared<CatalogSnapshot const>(version, std::move(tables));
    };

    InMemoryCatalog catalog(makeSnapshot(1));

    auto const replaced = catalog.findTable("users");
    catalog.replaceSnapshot(makeSnapshot(2));
    assert(replaced->name() == "users");

    // More changes than the old retire list of 8 could hold.
    auto const dropped = catalog.findTable("users");
    catalog.applyTableDropped(3, "users");
    for (std::uint64_t version = 4; version < 20; ++version) {
        catalog.applyTableCreated(version, TableSchema("orders", { }));
    }
    assert(dropped->name() == "users");
    assert(catalog.findTable("users") == nullptr);

    std::cout << "[PASS] Held table survives snapshot changes\n";
}

}//namespace

int main()
{
    testInitialLoad();
    testNoRefreshWhenVersionMatches();
    testRefreshWhenVersionChanges();
    testSecondRefreshNotNeeded();
    testHeldTableSurvivesSnapshotChanges();

    std::cout
        << "\nAll catalog cache tests passed.\n";

    return 0;
}