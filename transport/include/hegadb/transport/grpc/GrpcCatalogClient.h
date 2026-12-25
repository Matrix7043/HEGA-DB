#ifndef GRPC_CATALOG_CLIENT_H
#define GRPC_CATALOG_CLIENT_H

#include "catalog_service.grpc.pb.h"
#include "hegadb/transport/CatalogClientTransport.h"
#include "hegadb/transport/types/CatalogTypes.h"
#include <grpcpp/grpcpp.h>
#include <functional>
#include <memory>
#include <optional>

namespace hegadb::transport::grpc {

class GrpcCatalogClient final : public transport::CatalogClientTransport {
public:
    explicit GrpcCatalogClient(std::string const& address);

    transport::CatalogVersion getCatalogVersion() override;

    std::optional<transport::CatalogTable> getTable(
        std::string const& table_name) override;

    transport::CatalogDescription getCatalog() override;

    void subscribe(
    std::function<bool(transport::CatalogEvent const&)> on_event, std::stop_token stop) override;

private:
    std::unique_ptr<CatalogService::Stub> stub_;
};

}

#endif // !GRPC_CATALOG_CLIENT_H
