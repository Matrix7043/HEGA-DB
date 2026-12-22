#include <hegadb/plaintext_query_engine/PlanBuilder.h>

namespace hegadb::plaintext {

Result<std::unique_ptr<Operator>> buildOperatorTree([[maybe_unused]] Plan const& plan)
{
    return Status();
}

}
