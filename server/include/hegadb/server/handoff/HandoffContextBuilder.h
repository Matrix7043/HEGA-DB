#pragma once

#include <hegadb/server/handoff/HandoffContext.h>
#include "query.pb.h"

namespace hegadb::server::handoff {

class HandoffContextBuilder {
public:
    // Pulls snapshot from ServerMetricsRegistry::instance()
    HandoffContextBuilder& withServerMetrics();

    // Reads client_hints() fields from the proto message.
    // If the ClientHints message has all-zero fields (old client), this is a no-op.
    HandoffContextBuilder& withClientHints(protocol::ClientHints const& hints);

    // Analyses SelectStatement:
    //   - predicate_depth: depth of WHERE expression tree (nested ANDs/ORs/NOTs count)
    //   - num_predicates:  count of ComparisonExpr nodes in WHERE
    //   - has_join:        joins_size() > 0
    //   - num_projected_columns: projections_size() (0 means wildcard)
    //   - estimated_row_count:   0 (catalog row count not yet available at planning time)
    HandoffContextBuilder& withQueryProperties(protocol::SelectStatement const& stmt);

    HandoffContext build() const;

private:
    HandoffContext ctx_;

    // Recursively walks an Expression proto and returns the nesting depth.
    static uint32_t expressionDepth(protocol::Expression const& expr);

    // Recursively counts ComparisonExpr nodes.
    static uint32_t countComparisons(protocol::Expression const& expr);
};

} // namespace hegadb::server::handoff
