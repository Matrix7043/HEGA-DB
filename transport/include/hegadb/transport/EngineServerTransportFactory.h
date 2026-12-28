#ifndef ENGINE_SERVER_TRANSPORT_FACTORY_H
#define ENGINE_SERVER_TRANSPORT_FACTORY_H

#include "hegadb/transport/EngineServerTransport.h"

#include <memory>
#include <string>

namespace hegadb::transport {

class EngineServerTransportFactory {
public:
    static std::unique_ptr<EngineServerTransport> createGrpc(
        std::string const& addr);
};

}

#endif // !ENGINE_SERVER_TRANSPORT_FACTORY_H
