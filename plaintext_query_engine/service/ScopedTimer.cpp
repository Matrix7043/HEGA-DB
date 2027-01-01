#include <hegadb/logging/Logger.h>
#include <hegadb/plaintext_query_engine/service/ScopedTimer.h>

#include <chrono>
#include <ratio>

namespace hegadb::plaintext::service {

ScopedTimer::ScopedTimer(RequestContext const& context)
    : requestId_(context.requestId)
    , start_(context.start)
{
}

ScopedTimer::~ScopedTimer()
{
    try {
        std::chrono::duration<double, std::milli> const elapsed = std::chrono::steady_clock::now() - start_;
        logging::info("request={} event=timer duration_ms={:.3f}", requestId_, elapsed.count());
    } catch (...) {
        // An exception leaving a destructor ends the program. A lost log line
        // is the smaller loss.
    }
}

}
