#pragma once

#include <hegadb/server/handoff/HandoffPolicy.h>

namespace hegadb::server::handoff {

// Preserves current behaviour: always execute on server.
// Active until a formula-based policy is wired in.
class DefaultHandoffPolicy : public HandoffPolicy {
protected:
    HandoffDecision evaluate(HandoffContext const& ctx) const override {
        (void)ctx; // Suppress unused parameter warning
        return HandoffDecision::ExecuteOnServer;
    }
};

} // namespace hegadb::server::handoff
