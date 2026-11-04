#include <hegadb/server/handoff/HandoffContextBuilder.h>
#include <hegadb/server/metrics/ServerMetricsRegistry.h>
#include "query.pb.h"
#include <algorithm>

namespace hegadb::server::handoff {

HandoffContextBuilder& HandoffContextBuilder::withServerMetrics() {
    ctx_.server_metrics = metrics::ServerMetricsRegistry::instance().snapshot();
    return *this;
}

HandoffContextBuilder& HandoffContextBuilder::withClientHints(protocol::ClientHints const& hints) {
    ctx_.client_available_threads = hints.available_threads();
    ctx_.client_available_memory_bytes = hints.available_memory_bytes();
    ctx_.client_cpu_utilization_pct = hints.cpu_utilization_pct();
    return *this;
}

HandoffContextBuilder& HandoffContextBuilder::withQueryProperties(protocol::SelectStatement const& stmt) {
    ctx_.has_join = stmt.joins_size() > 0;
    ctx_.num_projected_columns = stmt.projections_size();
    ctx_.estimated_row_count = 0; // Not yet available
    
    if (stmt.has_where()) {
        ctx_.predicate_depth = expressionDepth(stmt.where());
        ctx_.num_predicates = countComparisons(stmt.where());
    } else {
        ctx_.predicate_depth = 0;
        ctx_.num_predicates = 0;
    }
    
    return *this;
}

HandoffContext HandoffContextBuilder::build() const {
    return ctx_;
}

uint32_t HandoffContextBuilder::expressionDepth(protocol::Expression const& expr) {
    if (expr.has_comparison_expr()) {
        return 1; // Leaf node
    } else if (expr.has_logical_expr()) {
        auto const& logical = expr.logical_expr();
        uint32_t left_depth = expressionDepth(logical.left());
        uint32_t right_depth = expressionDepth(logical.right());
        return 1 + std::max(left_depth, right_depth);
    } else if (expr.has_not_expr()) {
        auto const& not_expr = expr.not_expr();
        return 1 + expressionDepth(not_expr.child());
    } else {
        // column_ref, parameter_ref, wildcard
        return 0;
    }
}

uint32_t HandoffContextBuilder::countComparisons(protocol::Expression const& expr) {
    if (expr.has_comparison_expr()) {
        return 1;
    } else if (expr.has_logical_expr()) {
        auto const& logical = expr.logical_expr();
        return countComparisons(logical.left()) + countComparisons(logical.right());
    } else if (expr.has_not_expr()) {
        auto const& not_expr = expr.not_expr();
        return countComparisons(not_expr.child());
    } else {
        return 0;
    }
}

} // namespace hegadb::server::handoff
