#include "catalog.pb.h"
#include "catalog_service.grpc.pb.h"

#include <grpcpp/grpcpp.h>
#include <iostream>
#include <memory>
#include <string>

int main(int argc, char** argv)
{
    std::string address = (argc > 1) ? argv[1] : "localhost:50052";

    auto channel = grpc::CreateChannel(address, grpc::InsecureChannelCredentials());
    auto stub = hegadb::transport::grpc::CatalogService::NewStub(channel);

    grpc::ClientContext context;
    hegadb::protocol::catalog::SubscribeRequest request;
    auto reader = stub->Subscribe(&context, request);

    std::cout << "Subscribed to " << address << "...\n";

    hegadb::protocol::catalog::CatalogEvent event;
    while (reader->Read(&event)) {
        std::cout << "[v" << event.version() << "] ";

        if (event.has_snapshot()) {
            std::cout << "SNAPSHOT (" << event.snapshot().tables_size() << " tables):";
            for (auto const& t : event.snapshot().tables()) {
                std::cout << ' ' << t.name();
            }
            std::cout << '\n';
        } else if (event.has_table_created()) {
            std::cout << "CREATED table: " << event.table_created().table().name() << '\n';
        } else if (event.has_table_dropped()) {
            std::cout << "DROPPED table: " << event.table_dropped().table_name() << '\n';
        }
    }

    grpc::Status status = reader->Finish();
    std::cout << "Stream ended: " << status.error_message() << '\n';
    return 0;
}