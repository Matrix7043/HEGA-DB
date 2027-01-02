#pragma once

#include "Check.h"
#include "Tables.h"
#include "hegadb/catalog/db-client/CatalogCache.h"
#include "hegadb/catalog/service/CatalogService.h"

#include <thread>
#include <vector>

namespace hegadb::test {

// One round of queries against both sides while tables are changing.
inline void checkReads(
    catalog::CatalogCache const& cache, catalog::service::CatalogService const& service)
{
    auto const cached = cache.catalog().findTable("users");
    auto const served = service.getTable("users");
    auto const churned = cache.catalog().findTable("churn");
    CHECK(cached && served);

    std::this_thread::yield();

    CHECK(cached->columns().size() == 3 && served->columns().size() == 3);
    CHECK(!churned || churned->name() == "churn");
    CHECK(cache.catalog().version() <= service.getCatalogVersion());
}

// Creates and drops tables while readers query, then checks the cache converged.
// The cache must already be subscribed to the service.
inline void runQueriesDuringUpdates(
    catalog::CatalogCache const& cache, catalog::service::CatalogService& service, int rounds)
{
    constexpr int reader_count = 3;
    {
        std::vector<std::jthread> readers;
        for (int i = 0; i < reader_count; ++i) {
            readers.emplace_back([&](std::stop_token stop) {
                while (!stop.stop_requested())
                    checkReads(cache, service);
            });
        }

        for (int i = 0; i < rounds; ++i) {
            service.createTable(idTable("churn"));
            service.dropTable("churn");
        }
        service.createTable(idTable("last"));

        auto const version = service.getCatalogVersion();
        CHECK(waitUntil([&] { return cache.catalog().version() == version; }));
    }

    CHECK(cache.catalog().findTable("last") != nullptr);
    CHECK(cache.catalog().findTable("churn") == nullptr);
}

}
