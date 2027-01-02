// Service, hub, subscribe handler and cache under concurrent load, joined by an
// in-process transport. No gRPC, so ThreadSanitizer needs no suppressions.
#include "support/InProcessCatalogClient.h"
#include "support/QueriesDuringUpdates.h"

#include "hegadb/catalog/service/CatalogEventHub.h"
#include "hegadb/catalog/service/SampleTables.h"

#include <memory>

using hegadb::catalog::CatalogCache;
using hegadb::catalog::service::CatalogEventHub;
using hegadb::catalog::service::CatalogService;
using hegadb::test::InProcessCatalogClient;

int main()
{
    // A tiny log, so a slow subscriber also takes the full snapshot path.
    auto hub = std::make_shared<CatalogEventHub>(2);
    CatalogService service(hub, hegadb::catalog::service::sampleTables());
    InProcessCatalogClient client(service, *hub);
    CatalogCache cache(client);
    cache.initialize();
    cache.startSubscription();

    hegadb::test::runQueriesDuringUpdates(cache, service, 1000);

    hub->shutdown();
    cache.stopSubscription();
    std::cout << "All concurrency tests passed.\n";
}
