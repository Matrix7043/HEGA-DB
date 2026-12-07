#ifndef JOIN_OPERATOR_H
#define JOIN_OPERATOR_H

#include <hegadb/server/operators/Operator.h>
#include <hegadb/server/planner/ExpressionPlanner.h>
#include <hegadb/server/execution/EncryptedMask.h>
#include <memory>
#include <string>

namespace hegadb::server::operators {

/**
 * @brief Operator that performs homomorphic equi-joins between two tables
 *
 * Takes a left child (outer) and right child (inner), evaluates the join condition
 * across row pairs homomorphically, and emits an ExecutionBatch of size (N * M)
 * containing columns from both tables along with the computed EncryptedMask.
 */
class JoinOperator : public Operator {
public:
    JoinOperator(
        std::unique_ptr<Operator> left_child,
        std::unique_ptr<Operator> right_child,
        std::string left_table_name,
        std::string right_table_name,
        planner::ExprPtr join_condition,
        planner::ExprPtr where_predicate = nullptr
    );

    void open(execution::ExecutionContext& context) override;
    std::optional<execution::ExecutionBatch> next() override;
    void close() override;

    /**
     * @brief Push a WHERE predicate into the join so A-side and B-side
     *        predicates are evaluated at depth 0 before/during the join.
     */
    void setWherePredicate(planner::ExprPtr where_predicate);

    /**
     * @brief Restrict materialized Reference Table B columns to projected columns
     */
    void setProjectedColumns(std::vector<std::string> projected_columns);

    /**
     * @brief Get the accumulated join (and pushed WHERE) mask
     */
    execution::EncryptedMask getAccumulatedMask() const;

    /**
     * @brief Extract slot `slot_index` using `pt_basis` and broadcast across `target_slots`
     *        (or all N slots when `target_slots == 0`) using log2 rotate-and-add operations.
     */
    static lbcrypto::Ciphertext<lbcrypto::DCRTPoly> extractAndBroadcast(
        lbcrypto::Ciphertext<lbcrypto::DCRTPoly> const& ct,
        size_t slot_index,
        lbcrypto::Plaintext const& pt_basis,
        lbcrypto::CryptoContext<lbcrypto::DCRTPoly> const& ctx,
        size_t target_slots = 0
    );

private:
    void initializeTables();
    void prepareWherePredicates();
    void prepareBasisPlaintexts(lbcrypto::CryptoContext<lbcrypto::DCRTPoly> const& ctx);

    std::unique_ptr<Operator> left_child_;
    std::unique_ptr<Operator> right_child_;
    std::string left_table_name_;
    std::string right_table_name_;
    planner::ExprPtr join_condition_;
    planner::ExprPtr where_predicate_;
    std::vector<std::string> projected_columns_;
    execution::ExecutionContext* context_ = nullptr;
    std::unique_ptr<execution::EncryptedMask> accumulated_mask_;

    bool initialized_ = false;
    bool fact_is_left_ = true;
    size_t fact_batch_idx_ = 0;

    std::string fact_table_name_;
    std::string ref_table_name_;
    std::string fact_key_col_;
    std::string ref_key_col_;

    std::vector<execution::ExecutionBatch> fact_batches_;
    std::vector<execution::ExecutionBatch> ref_batches_;
    std::vector<planner::ExprPtr> fact_where_preds_;
    std::vector<planner::ExprPtr> ref_where_preds_;
    std::vector<lbcrypto::Ciphertext<lbcrypto::DCRTPoly>> ref_where_masks_;
    std::vector<lbcrypto::Plaintext> basis_plaintexts_;
};

} // namespace hegadb::server::operators

#endif // JOIN_OPERATOR_H
