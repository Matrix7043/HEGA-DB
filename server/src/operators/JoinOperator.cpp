#include <hegadb/server/operators/JoinOperator.h>
#include <hegadb/server/evaluator/ComparisonEvaluator.h>
#include <hegadb/server/evaluator/LogicalEvaluator.h>
#include <hegadb/server/evaluator/PredicateEvaluator.h>
#include <hegadb/logging/Logger.h>
#include <algorithm>
#include <stdexcept>
#include <utility>
#include <variant>
#include <vector>

namespace hegadb::server::operators {

namespace {

void collectConjuncts(planner::ExprPtr const& expr, std::vector<planner::ExprPtr>& out)
{
    if (!expr) {
        return;
    }
    if (auto const* logical = std::get_if<planner::LogicalExpr>(&(*expr));
        logical && logical->op == operations::LogicalOp::AND) {
        collectConjuncts(logical->left, out);
        collectConjuncts(logical->right, out);
        return;
    }
    out.push_back(expr);
}

void analyzeTableUsage(
    planner::ExprPtr const& expr,
    std::string const& fact_name,
    std::string const& ref_name,
    execution::ExecutionBatch const& fact_sample,
    execution::ExecutionBatch const& ref_sample,
    bool& uses_fact,
    bool& uses_ref)
{
    if (!expr) {
        return;
    }
    std::visit([&](auto&& node) {
        using T = std::decay_t<decltype(node)>;
        if constexpr (std::is_same_v<T, planner::ColumnRefExpr>) {
            if (!node.table.empty()) {
                if (node.table == fact_name) {
                    uses_fact = true;
                } else if (node.table == ref_name) {
                    uses_ref = true;
                } else {
                    throw std::runtime_error("Unknown table in WHERE predicate: " + node.table);
                }
                return;
            }
            bool in_fact = fact_sample.hasColumn(node.column);
            bool in_ref = ref_sample.hasColumn(node.column);
            if (in_fact && in_ref) {
                throw std::runtime_error(
                    "Ambiguous column '" + node.column + "' in WHERE predicate (qualify with table name)");
            }
            if (!in_fact && !in_ref) {
                throw std::runtime_error("Column not found in joined tables: " + node.column);
            }
            if (in_fact) {
                uses_fact = true;
            } else {
                uses_ref = true;
            }
        } else if constexpr (std::is_same_v<T, planner::ComparisonExpr>) {
            analyzeTableUsage(node.left, fact_name, ref_name, fact_sample, ref_sample, uses_fact, uses_ref);
            analyzeTableUsage(node.right, fact_name, ref_name, fact_sample, ref_sample, uses_fact, uses_ref);
        } else if constexpr (std::is_same_v<T, planner::LogicalExpr>) {
            analyzeTableUsage(node.left, fact_name, ref_name, fact_sample, ref_sample, uses_fact, uses_ref);
            analyzeTableUsage(node.right, fact_name, ref_name, fact_sample, ref_sample, uses_fact, uses_ref);
        } else if constexpr (std::is_same_v<T, planner::NotExpr>) {
            analyzeTableUsage(node.child, fact_name, ref_name, fact_sample, ref_sample, uses_fact, uses_ref);
        }
    }, *expr);
}

execution::EncryptedMask combineMasksBalancedAND(
    std::vector<execution::EncryptedMask> masks,
    evaluator::LogicalEvaluator& logical_eval)
{
    if (masks.empty()) {
        throw std::runtime_error("combineMasksBalancedAND called with empty mask vector");
    }
    while (masks.size() > 1) {
        std::vector<execution::EncryptedMask> next_level;
        next_level.reserve((masks.size() + 1) / 2);
        for (size_t i = 0; i + 1 < masks.size(); i += 2) {
            next_level.push_back(logical_eval.evaluateAND(masks[i], masks[i + 1]));
        }
        if (masks.size() % 2 == 1) {
            next_level.push_back(std::move(masks.back()));
        }
        masks = std::move(next_level);
    }
    return std::move(masks[0]);
}

std::pair<bool, std::string> resolveJoinOperand(
    planner::ColumnRefExpr const& col_ref,
    std::string const& left_name,
    std::string const& right_name,
    execution::ExecutionBatch const& left_sample,
    execution::ExecutionBatch const& right_sample)
{
    if (!col_ref.table.empty()) {
        if (col_ref.table == left_name) {
            return { true, col_ref.column };
        }
        if (col_ref.table == right_name) {
            return { false, col_ref.column };
        }
        throw std::runtime_error("Unknown table in join condition: " + col_ref.table);
    }

    bool in_left = left_sample.hasColumn(col_ref.column);
    bool in_right = right_sample.hasColumn(col_ref.column);
    if (in_left && !in_right) {
        return { true, col_ref.column };
    }
    if (in_right && !in_left) {
        return { false, col_ref.column };
    }
    throw std::runtime_error("Cannot resolve unqualified join column: " + col_ref.column);
}

void addBatchColumns(
    execution::ExecutionBatch& out,
    execution::ExecutionBatch const& src,
    std::string const& table_name,
    bool add_unqualified)
{
    for (auto const& col_name : src.getColumnNames()) {
        auto const& ct = src.getColumn(col_name);
        out.addColumn(table_name + "." + col_name, ct);
        if (add_unqualified && !out.hasColumn(col_name)) {
            out.addColumn(col_name, ct);
        }
    }
}

} // namespace

JoinOperator::JoinOperator(
    std::unique_ptr<Operator> left_child,
    std::unique_ptr<Operator> right_child,
    std::string left_table_name,
    std::string right_table_name,
    planner::ExprPtr join_condition,
    planner::ExprPtr where_predicate)
    : left_child_(std::move(left_child))
    , right_child_(std::move(right_child))
    , left_table_name_(std::move(left_table_name))
    , right_table_name_(std::move(right_table_name))
    , join_condition_(std::move(join_condition))
    , where_predicate_(std::move(where_predicate))
{
}

void JoinOperator::setWherePredicate(planner::ExprPtr where_predicate)
{
    where_predicate_ = std::move(where_predicate);
}

void JoinOperator::setProjectedColumns(std::vector<std::string> projected_columns)
{
    projected_columns_ = std::move(projected_columns);
}

void JoinOperator::open(execution::ExecutionContext& context)
{
    context_ = &context;
    left_child_->open(context);
    right_child_->open(context);
    initialized_ = false;
    fact_is_left_ = true;
    fact_batch_idx_ = 0;
    fact_batches_.clear();
    ref_batches_.clear();
    fact_where_preds_.clear();
    ref_where_preds_.clear();
    ref_where_masks_.clear();
    basis_plaintexts_.clear();
    accumulated_mask_.reset();
}

lbcrypto::Ciphertext<lbcrypto::DCRTPoly> JoinOperator::extractAndBroadcast(
    lbcrypto::Ciphertext<lbcrypto::DCRTPoly> const& ct,
    size_t slot_index,
    lbcrypto::Plaintext const& pt_basis,
    lbcrypto::CryptoContext<lbcrypto::DCRTPoly> const& ctx,
    size_t target_slots)
{
    auto isolated = ctx->EvalMult(ct, pt_basis);
    if (slot_index > 0) {
        isolated = ctx->EvalRotate(isolated, static_cast<int32_t>(slot_index));
    }

    uint32_t ring_dim = ctx->GetRingDimension();
    uint32_t limit = (target_slots > 0 && target_slots < ring_dim)
        ? static_cast<uint32_t>(target_slots)
        : ring_dim;
    for (uint32_t step = 1; step < limit; step *= 2) {
        auto rotated = ctx->EvalRotate(isolated, -static_cast<int32_t>(step));
        isolated = ctx->EvalAdd(isolated, rotated);
    }
    return isolated;
}

void JoinOperator::prepareBasisPlaintexts(
    lbcrypto::CryptoContext<lbcrypto::DCRTPoly> const& ctx)
{
    size_t max_ref_rows = 0;
    for (auto const& batch : ref_batches_) {
        max_ref_rows = std::max(max_ref_rows, batch.getRowCount());
    }

    uint32_t ring_dim = ctx->GetRingDimension();
    if (max_ref_rows > ring_dim) {
        throw std::runtime_error("Reference table batch row count exceeds ring dimension");
    }

    basis_plaintexts_.clear();
    basis_plaintexts_.reserve(max_ref_rows);
    std::vector<int64_t> basis(ring_dim, 0);
    for (size_t i = 0; i < max_ref_rows; ++i) {
        basis[i] = 1;
        basis_plaintexts_.push_back(ctx->MakePackedPlaintext(basis));
        basis[i] = 0;
    }
}

void JoinOperator::prepareWherePredicates()
{
    fact_where_preds_.clear();
    ref_where_preds_.clear();
    ref_where_masks_.clear();

    if (!where_predicate_) {
        return;
    }

    std::vector<planner::ExprPtr> conjuncts;
    collectConjuncts(where_predicate_, conjuncts);

    auto const& fact_sample = fact_batches_.front();
    auto const& ref_sample = ref_batches_.front();

    for (auto const& pred : conjuncts) {
        bool uses_fact = false;
        bool uses_ref = false;
        analyzeTableUsage(
            pred, fact_table_name_, ref_table_name_,
            fact_sample, ref_sample, uses_fact, uses_ref);

        if (uses_fact && uses_ref) {
            throw std::runtime_error(
                "Cross-table OR/NOT/comparison in WHERE is not supported within LHE depth budget");
        }
        if (uses_ref) {
            ref_where_preds_.push_back(pred);
        } else {
            fact_where_preds_.push_back(pred);
        }
    }

    if (!ref_where_preds_.empty()) {
        evaluator::PredicateEvaluator pred_eval(*context_);
        evaluator::LogicalEvaluator logical_eval(context_->getCryptoContext());
        ref_where_masks_.reserve(ref_batches_.size());

        for (auto const& rb : ref_batches_) {
            std::vector<execution::EncryptedMask> batch_masks;
            batch_masks.reserve(ref_where_preds_.size());
            for (auto const& pred : ref_where_preds_) {
                batch_masks.push_back(pred_eval.evaluate(pred, rb));
            }
            auto combined = combineMasksBalancedAND(std::move(batch_masks), logical_eval);
            ref_where_masks_.push_back(combined.getCiphertext().getCiphertext());
        }
    }
}

void JoinOperator::initializeTables()
{
    initialized_ = true;

    std::vector<execution::ExecutionBatch> left_batches;
    std::vector<execution::ExecutionBatch> right_batches;
    size_t total_left_rows = 0;
    size_t total_right_rows = 0;

    while (auto b = left_child_->next()) {
        if (b->getRowCount() > 0) {
            total_left_rows += b->getRowCount();
            left_batches.push_back(std::move(*b));
        }
    }
    while (auto b = right_child_->next()) {
        if (b->getRowCount() > 0) {
            total_right_rows += b->getRowCount();
            right_batches.push_back(std::move(*b));
        }
    }

    if (total_left_rows == 0 || total_right_rows == 0) {
        return;
    }

    auto const* comp = std::get_if<planner::ComparisonExpr>(&(*join_condition_));
    if (!comp || comp->op != operations::ComparisonOp::EQ) {
        throw std::runtime_error("JoinOperator only supports equi-join (EQ) condition");
    }
    auto const* left_ref = std::get_if<planner::ColumnRefExpr>(&(*comp->left));
    auto const* right_ref = std::get_if<planner::ColumnRefExpr>(&(*comp->right));
    if (!left_ref || !right_ref) {
        throw std::runtime_error("Join condition operands must be ColumnRefs");
    }

    auto op1 = resolveJoinOperand(
        *left_ref, left_table_name_, right_table_name_, left_batches.front(), right_batches.front());
    auto op2 = resolveJoinOperand(
        *right_ref, left_table_name_, right_table_name_, left_batches.front(), right_batches.front());
    if (op1.first == op2.first) {
        throw std::runtime_error("Join condition must compare one column from each table");
    }

    std::string left_key = op1.first ? op1.second : op2.second;
    std::string right_key = op1.first ? op2.second : op1.second;

    // Larger table becomes Fact Table A (SIMD packed); smaller becomes Reference Table B (broadcast).
    fact_is_left_ = (total_left_rows >= total_right_rows);
    if (fact_is_left_) {
        fact_table_name_ = left_table_name_;
        ref_table_name_ = right_table_name_;
        fact_key_col_ = std::move(left_key);
        ref_key_col_ = std::move(right_key);
        fact_batches_ = std::move(left_batches);
        ref_batches_ = std::move(right_batches);
    } else {
        fact_table_name_ = right_table_name_;
        ref_table_name_ = left_table_name_;
        fact_key_col_ = std::move(right_key);
        ref_key_col_ = std::move(left_key);
        fact_batches_ = std::move(right_batches);
        ref_batches_ = std::move(left_batches);
    }

    auto ctx = context_->getCryptoContext().getBFVContext();
    prepareBasisPlaintexts(ctx);
    prepareWherePredicates();

    logging::debug("JoinOperator: Fact table '{}' ({} rows) joined with Reference table '{}' ({} rows)",
        fact_table_name_,
        fact_is_left_ ? total_left_rows : total_right_rows,
        ref_table_name_,
        fact_is_left_ ? total_right_rows : total_left_rows);
}

std::optional<execution::ExecutionBatch> JoinOperator::next()
{
    if (!context_) {
        return std::nullopt;
    }

    if (!initialized_) {
        initializeTables();
    }

    if (fact_batch_idx_ >= fact_batches_.size()) {
        return std::nullopt;
    }

    auto const& fact_batch = fact_batches_[fact_batch_idx_++];
    auto const& fact_key_wrapper = fact_batch.getColumn(fact_key_col_);
    if (fact_key_wrapper.getSchemeType() != crypto::SchemeType::BFV) {
        throw std::runtime_error("JoinOperator only supports BFV-encrypted join keys");
    }

    auto ctx = context_->getCryptoContext().getBFVContext();
    evaluator::ComparisonEvaluator comp_eval(context_->getCryptoContext());

    // Collect projected BFV reference columns to materialize for matched rows
    std::vector<std::string> ref_col_names;
    for (auto const& col_name : ref_batches_.front().getColumnNames()) {
        if (projected_columns_.empty()) {
            ref_col_names.push_back(col_name);
            continue;
        }
        std::string qualified = ref_table_name_ + "." + col_name;
        for (auto const& proj : projected_columns_) {
            if (proj == qualified || proj == col_name) {
                ref_col_names.push_back(col_name);
                break;
            }
        }
    }

    size_t const fact_rows = fact_batch.getRowCount();
    std::map<std::string, lbcrypto::Ciphertext<lbcrypto::DCRTPoly>> joined_ref_cols;
    lbcrypto::Ciphertext<lbcrypto::DCRTPoly> join_mask_ct = nullptr;

    for (size_t rb_idx = 0; rb_idx < ref_batches_.size(); ++rb_idx) {
        auto const& ref_batch = ref_batches_[rb_idx];
        auto const& ref_key_wrapper = ref_batch.getColumn(ref_key_col_);
        if (ref_key_wrapper.getSchemeType() != crypto::SchemeType::BFV) {
            throw std::runtime_error("JoinOperator only supports BFV-encrypted join keys");
        }
        auto ref_key_ct = ref_key_wrapper.getCiphertext();

        for (size_t i = 0; i < ref_batch.getRowCount(); ++i) {
            auto const& pt_basis = basis_plaintexts_[i];
            auto b_key_bcast = extractAndBroadcast(ref_key_ct, i, pt_basis, ctx, fact_rows);
            crypto::OpenFHECiphertext b_key_wrapper(
                b_key_bcast, crypto::SchemeType::BFV, ref_key_wrapper.getOriginalType());

            auto m_join_i_mask = comp_eval.evaluate(
                fact_key_wrapper, operations::ComparisonOp::EQ, b_key_wrapper);
            auto m_join_i = m_join_i_mask.getCiphertext().getCiphertext();

            if (!ref_where_masks_.empty()) {
                auto b_where_bcast = extractAndBroadcast(
                    ref_where_masks_[rb_idx], i, pt_basis, ctx, fact_rows);
                m_join_i = ctx->EvalMult(m_join_i, b_where_bcast);
                ctx->RelinearizeInPlace(m_join_i);
            }

            join_mask_ct = (!join_mask_ct) ? m_join_i : ctx->EvalAdd(join_mask_ct, m_join_i);

            for (auto const& col_name : ref_col_names) {
                auto const& ref_col_wrapper = ref_batch.getColumn(col_name);
                if (ref_col_wrapper.getSchemeType() != crypto::SchemeType::BFV) {
                    throw std::runtime_error(
                        "JoinOperator cannot join non-BFV column '" + col_name + "'");
                }
                auto b_val_bcast = (col_name == ref_key_col_)
                    ? b_key_bcast
                    : extractAndBroadcast(ref_col_wrapper.getCiphertext(), i, pt_basis, ctx, fact_rows);
                auto matched_i = ctx->EvalMult(b_val_bcast, m_join_i);
                ctx->RelinearizeInPlace(matched_i);

                auto it = joined_ref_cols.find(col_name);
                if (it == joined_ref_cols.end()) {
                    joined_ref_cols.emplace(col_name, std::move(matched_i));
                } else {
                    it->second = ctx->EvalAdd(it->second, matched_i);
                }
            }
        }
    }

    // Build output batch aligned to Fact Table A slots (left-table priority for unqualified names)
    execution::ExecutionBatch output_batch;
    output_batch.setRowCount(fact_batch.getRowCount());

    execution::ExecutionBatch joined_ref_batch;
    joined_ref_batch.setRowCount(fact_batch.getRowCount());
    for (auto const& col_name : ref_col_names) {
        auto const& sample_col = ref_batches_.front().getColumn(col_name);
        joined_ref_batch.addColumn(
            col_name,
            crypto::OpenFHECiphertext(
                joined_ref_cols.at(col_name),
                sample_col.getSchemeType(),
                sample_col.getOriginalType(),
                sample_col.getStringLength()));
    }

    if (fact_is_left_) {
        addBatchColumns(output_batch, fact_batch, fact_table_name_, true);
        addBatchColumns(output_batch, joined_ref_batch, ref_table_name_, true);
    } else {
        addBatchColumns(output_batch, joined_ref_batch, ref_table_name_, true);
        addBatchColumns(output_batch, fact_batch, fact_table_name_, true);
    }

    execution::EncryptedMask final_mask(
        crypto::OpenFHECiphertext(
            join_mask_ct, crypto::SchemeType::BFV, types::DataType::Boolean),
        execution::MaskKind::DIFF_NONZERO);

    if (!fact_where_preds_.empty()) {
        evaluator::PredicateEvaluator pred_eval(*context_);
        evaluator::LogicalEvaluator logical_eval(context_->getCryptoContext());

        std::vector<execution::EncryptedMask> fact_masks;
        fact_masks.reserve(fact_where_preds_.size());
        for (auto const& pred : fact_where_preds_) {
            fact_masks.push_back(pred_eval.evaluate(pred, fact_batch));
        }
        auto fact_where_mask = combineMasksBalancedAND(std::move(fact_masks), logical_eval);
        final_mask = logical_eval.evaluateAND(final_mask, fact_where_mask);
    }

    accumulated_mask_ = std::make_unique<execution::EncryptedMask>(std::move(final_mask));
    return output_batch;
}

void JoinOperator::close()
{
    if (left_child_) left_child_->close();
    if (right_child_) right_child_->close();
}

execution::EncryptedMask JoinOperator::getAccumulatedMask() const
{
    if (!accumulated_mask_) {
        throw std::runtime_error("No accumulated join mask available");
    }
    return *accumulated_mask_;
}

} // namespace hegadb::server::operators
