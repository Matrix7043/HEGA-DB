#ifndef ENGINE_CLIENT_TRANSPORT_H
#define ENGINE_CLIENT_TRANSPORT_H

#include "hegadb/transport/types/EngineTypes.h"

#include <functional>
#include <string>

namespace hegadb::transport {

class EngineClientTransport {
public:
    // Return false to cancel the call.
    using BatchCallback = std::function<bool(EngineResultBatch const&)>;

    virtual ~EngineClientTransport() = default;

    // Calls callback for every message, the closing batch included, and returns
    // the closing batch's status. Throws std::runtime_error if the call itself
    // fails (server unreachable, handler threw, stream cut short).
    virtual EngineStatus executeStream(
        EngineRequest const& request,
        BatchCallback callback) = 0;

    // The service's metrics as Prometheus text. Throws std::runtime_error if
    // the call fails.
    virtual std::string metrics() = 0;
};

}

#endif // !ENGINE_CLIENT_TRANSPORT_H
