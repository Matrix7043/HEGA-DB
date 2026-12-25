#ifndef CATALOG_CACHE_H
#define CATALOG_CACHE_H

#include "hegadb/catalog/Catalog.h"
#include "hegadb/catalog/db-client/InMemoryCatalog.h"
#include "hegadb/transport/CatalogClientTransport.h"

#include <memory>
#include <condition_variable>
#include <mutex>
#include <stop_token>
#include <string>
#include <thread>

namespace hegadb::catalog {

class CatalogCache{
public:
    explicit CatalogCache(
        transport::CatalogClientTransport& client);

    Catalog const& catalog() const;

    bool refreshIfNeeded();

    void initialize();

    std::shared_ptr<InMemoryCatalog> sharedCatalog() const;

    using ErrorHandler = std::function<void(std::string const&)>;
    
    void startSubscription(ErrorHandler on_error = nullptr);
    
    void stopSubscription();

private:

    void subscriptionLoop(std::stop_token stop);
    bool onEvent(transport::CatalogEvent const& event);
    transport::CatalogClientTransport& client_;
    std::shared_ptr<InMemoryCatalog> catalog_;
    ErrorHandler on_error_;
    std::mutex wake_mutex_;
    std::condition_variable_any wake_;
    SchemaVersion last_version_ { 0 };
    bool synced_ { false };
    bool received_ { false };
    std::jthread subscriber_;   
};

}

#endif // !CATALOG_CACHE_H
