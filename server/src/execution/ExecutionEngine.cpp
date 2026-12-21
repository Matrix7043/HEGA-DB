#include <hegadb/server/execution/ExecutionEngine.h>
#include <hegadb/server/monitoring/ScopedMonitor.h>
#include <hegadb/server/operators/FilterOperator.h>
#include <hegadb/server/operators/JoinOperator.h>
#include <hegadb/server/operators/ProjectionOperator.h>
#include <hegadb/server/evaluator/LogicalEvaluator.h>
#include <hegadb/server/result/MaskedRowsResultStrategy.h>
#include <hegadb/server/result/RowsAndMaskResultStrategy.h>
#include <hegadb/crypto/OpenFHECiphertext.h>
#include <hegadb/types/DataType.h>
#include <stdexcept>
#include <optional>

namespace hegadb::server::execution {

ExecutionResult ExecutionEngine::execute(
    ExecutionPlan& plan,
    ExecutionContext& context)
{

    if (!plan.isValid()) {
        throw std::runtime_error("Invalid execution plan");
    }

    auto& root = plan.getRoot();
    auto const& req_id = context.getRequestId();

    // Identify operators in the plan
    operators::FilterOperator* filter_op = nullptr;
    operators::JoinOperator* join_op = nullptr;
    bool has_proj = false;

    operators::Operator* current = &root;
    if (auto* proj_op = dynamic_cast<operators::ProjectionOperator*>(current)) {
        has_proj = true;
        current = proj_op->getChild();
    }
    if (auto* f_op = dynamic_cast<operators::FilterOperator*>(current)) {
        filter_op = f_op;
        current = f_op->getChild();
    }
    if (auto* j_op = dynamic_cast<operators::JoinOperator*>(current)) {
        join_op = j_op;
    }

    std::string op_pipeline = std::string(has_proj ? "Proj+" : "")
        + (filter_op ? "Filter+" : "")
        + (join_op ? "Join" : "TableScan");

    if (join_op != nullptr && filter_op != nullptr) {
        join_op->setWherePredicate(filter_op->getPredicate());
        filter_op->setBypass(true);
    }
    if (join_op != nullptr) {
        if (auto* proj_op = dynamic_cast<operators::ProjectionOperator*>(&root)) {
            join_op->setProjectedColumns(proj_op->getColumnNames());
        }
    }

    // Execute the plan
    {
        monitoring::ScopedMonitor open_mon("engine.open", req_id, spdlog::level::debug, false);
        open_mon.field("pipeline", op_pipeline);
        root.open(context);
    }

    // Collect all result batches
    std::vector<ExecutionBatch> batches;
    std::size_t total_rows = 0;
    {
        monitoring::ScopedMonitor next_mon("engine.next_loop", req_id, spdlog::level::debug, true);
        next_mon.field("pipeline", op_pipeline);
        while (auto batch = root.next()) {
            total_rows += batch->getRowCount();
            batches.push_back(std::move(*batch));
        }
        next_mon.field("batches", batches.size())
            .field("rows", total_rows);
    }

    {
        monitoring::ScopedMonitor close_mon("engine.close", req_id, spdlog::level::debug, false);
        root.close();
    }

    // Build result
    ExecutionResult result;
    result.setResultMode(context.getResultMode());

    for (auto& batch : batches) {
        result.addBatch(std::move(batch));
    }

    // Extract and combine masks if present
    std::optional<EncryptedMask> final_mask;

    if (join_op != nullptr) {
        try {
            final_mask = join_op->getAccumulatedMask();
        } catch (std::exception const& e) {
            // JoinOperator may not have a mask if no data was processed
        }
    }

    if (filter_op != nullptr && !filter_op->isBypassed()) {
        try {
            auto f_mask = filter_op->getAccumulatedMask();
            if (final_mask.has_value()) {
                monitoring::ScopedMonitor mask_mon("engine.mask_combine", req_id, spdlog::level::debug, true);
                evaluator::LogicalEvaluator logical_eval(context.getCryptoContext());
                final_mask = logical_eval.evaluateAND(*final_mask, f_mask);
            } else {
                final_mask = std::move(f_mask);
            }
        } catch (std::exception const& e) {
            // FilterOperator may not have a mask if no data was processed
        }
    }

    if (final_mask.has_value()) {
        result.setEncryptedMask(std::move(*final_mask));
    }

    return result;
}

} // namespace hegadb::server::execution
