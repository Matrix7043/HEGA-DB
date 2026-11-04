#include <hegadb/server/handoff/HandoffPolicy.h>
#include <hegadb/server/metrics/ComponentLogger.h>

namespace hegadb::server::handoff {

HandoffDecision HandoffPolicy::decide(HandoffContext const& ctx) const {
    onDecisionRequested(ctx);
    auto decision = evaluate(ctx);
    onDecisionMade(ctx, decision);
    return decision;
}

void HandoffPolicy::onDecisionRequested(HandoffContext const& ctx) const {
    metrics::ComponentLogger::get("handoff")->debug(
        "Handoff decision requested: active_queries={} cpu={:.1f}% depth={} rows={}",
        ctx.server_metrics.active_query_count,
        ctx.server_metrics.cpu_utilization_pct,
        ctx.predicate_depth,
        ctx.estimated_row_count);
}

void HandoffPolicy::onDecisionMade(HandoffContext const& ctx, HandoffDecision decision) const {
    std::string decision_str = (decision == HandoffDecision::ExecuteOnServer) ? "SERVER" : "CLIENT";
    metrics::ComponentLogger::get("handoff")->info(
        "Handoff decision: {} (server_cpu={:.1f}% active_queries={} depth={})",
        decision_str,
        ctx.server_metrics.cpu_utilization_pct,
        ctx.server_metrics.active_query_count,
        ctx.predicate_depth);
}

} // namespace hegadb::server::handoff
