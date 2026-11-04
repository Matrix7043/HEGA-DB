#pragma once

namespace hegadb::server::handoff {

enum class HandoffDecision {
    ExecuteOnServer,
    ExecuteOnClient,
};

} // namespace hegadb::server::handoff
