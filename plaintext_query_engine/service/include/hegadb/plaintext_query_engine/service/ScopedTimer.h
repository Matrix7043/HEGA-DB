#ifndef PLAINTEXT_QUERY_ENGINE_SERVICE_SCOPED_TIMER_H
#define PLAINTEXT_QUERY_ENGINE_SERVICE_SCOPED_TIMER_H

#include <hegadb/plaintext_query_engine/RequestContext.h>

#include <chrono>
#include <string>

namespace hegadb::plaintext::service {

// Logs how long a request took when it goes out of scope, on every way out:
// the end, a return or an exception. Give it a name, or it dies at once.
class ScopedTimer {

public:
    explicit ScopedTimer(RequestContext const& context);
    ~ScopedTimer();

    // A copy would log a second time.
    ScopedTimer(ScopedTimer const&) = delete;
    ScopedTimer& operator=(ScopedTimer const&) = delete;

private:
    // Copies, so the timer may outlive the context.
    std::string requestId_;
    std::chrono::steady_clock::time_point start_;
};

}

#endif // !PLAINTEXT_QUERY_ENGINE_SERVICE_SCOPED_TIMER_H
