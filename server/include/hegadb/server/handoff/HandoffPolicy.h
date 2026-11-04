#pragma once

#include <hegadb/server/handoff/HandoffContext.h>
#include <hegadb/server/handoff/HandoffDecision.h>

namespace hegadb::server::handoff {

class HandoffPolicy {
public:
    virtual ~HandoffPolicy() = default;

    // Non-virtual public entry point. Calls the three hooks in order.
    // Marked final so subclasses cannot override the lifecycle.
    HandoffDecision decide(HandoffContext const& ctx) const;

protected:
    // The ONLY method a subclass must override.
    virtual HandoffDecision evaluate(HandoffContext const& ctx) const = 0;

    // Optional tracing hooks — default implementations log via ComponentLogger.
    virtual void onDecisionRequested(HandoffContext const& ctx) const;
    virtual void onDecisionMade(HandoffContext const& ctx, HandoffDecision decision) const;
};

} // namespace hegadb::server::handoff
