#ifndef ENGINE_SERVER_TRANSPORT_H
#define ENGINE_SERVER_TRANSPORT_H

#include "hegadb/transport/types/EngineTypes.h"

#include <functional>
#include <string>

namespace hegadb::transport {

// Sends one batch to the client. Returns false when the client has gone; the
// handler should then stop.
using EngineBatchWriter = std::function<bool(EngineResultBatch const&)>;

class EngineServerTransport {
public:
    using RequestHandler = std::function<void(EngineRequest const&, EngineBatchWriter)>;
    using MetricsProvider = std::function<std::string()>;

    virtual ~EngineServerTransport() = default;

    // Call before start(). The handler runs on several threads at once.
    virtual void setRequestHandler(RequestHandler handler) = 0;

    // Call before start(). Returns the text GetMetrics answers with. Runs on
    // several threads at once.
    virtual void setMetricsProvider(MetricsProvider provider) = 0;

    // Returns once the server is listening. Throws std::runtime_error if it can't.
    virtual void start() = 0;

    // Blocks until another thread calls shutdown().
    virtual void wait() = 0;
    virtual void shutdown() = 0;

    // After start(), port 0 is replaced by the port really in use.
    virtual std::string address() const = 0;
};

}

#endif // !ENGINE_SERVER_TRANSPORT_H
