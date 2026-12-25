#ifndef CATALOG_CLIENT_TRANSPORT_H
#define CATALOG_CLIENT_TRANSPORT_H

#include <optional>
#include <functional>
#include <stop_token>
#include "types/CatalogTypes.h"


namespace hegadb::transport {

class CatalogClientTransport {
public:
    virtual ~CatalogClientTransport() = default;

    virtual CatalogVersion getCatalogVersion() = 0;

    virtual std::optional<CatalogTable>
    getTable(std::string const& table_name) = 0;

    virtual CatalogDescription getCatalog() = 0;

    virtual void subscribe(
    std::function<bool(CatalogEvent const&)> on_event, std::stop_token stop)=0;
};

}

#endif // !CATALOG_CLIENT_TRANSPORT_H
