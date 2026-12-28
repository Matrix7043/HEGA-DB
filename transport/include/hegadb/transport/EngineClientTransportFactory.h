#ifndef ENGINE_CLIENT_TRANSPORT_FACTORY_H
#define ENGINE_CLIENT_TRANSPORT_FACTORY_H

#include "hegadb/transport/EngineClientTransport.h"

#include <memory>
#include <string>

namespace hegadb::transport {

class EngineClientTransportFactory {
public:
    static std::unique_ptr<EngineClientTransport> createGrpc(
        std::string const& addr);
};

}

#endif // !ENGINE_CLIENT_TRANSPORT_FACTORY_H
