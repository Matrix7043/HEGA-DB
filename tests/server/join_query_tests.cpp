/**
 * @file join_query_tests.cpp
 * @brief Comprehensive tests for LHE Fact-A / Reference-B Equi-Join + WHERE queries.
 *
 * Data layout after JoinOperator (larger table = Fact Table A, smaller = Reference Table B):
 *   - Output batch has |A_batch| rows aligned to Fact Table A's slots [0 .. |A_batch|-1].
 *   - Fact Table A columns remain untouched at depth 0.
 *   - Reference Table B columns are joined via extractAndBroadcast + EQ accumulation (depth 17-18).
 *   - Validity mask (M_join [& M_where]) is returned alongside columns via RESULT_MODE_ROWS_AND_MASK,
 *     preserving signed [-128, 127] values including real 0s.
 */

#include <gtest/gtest.h>
#include <hegadb/catalog/db-client/InMemoryCatalog.h>
#include <hegadb/catalog/TableSchema.h>
#include <hegadb/catalog/ColumnSchema.h>
#include <hegadb/crypto/OpenFHEContext.h>
#include <hegadb/crypto/OpenFHECiphertext.h>
#include <hegadb/server/execution/ExecutionBatch.h>
#include <hegadb/server/execution/ExecutionContext.h>
#include <hegadb/server/execution/ExecutionEngine.h>
#include <hegadb/server/execution/ExecutionPlan.h>
#include <hegadb/server/execution/QueryExecutor.h>
#include <hegadb/server/operators/FilterOperator.h>
#include <hegadb/server/operators/JoinOperator.h>
#include <hegadb/server/operators/ProjectionOperator.h>
#include <hegadb/server/planner/ExpressionPlanner.h>
#include <hegadb/server/planner/QueryPlanner.h>
#include <hegadb/server/storage/EncryptedTable.h>
#include <hegadb/server/storage/StorageManager.h>
#include <hegadb/operations/ComparisonOp.h>
#include <hegadb/operations/LogicalOp.h>
#include "query.pb.h"

#include <memory>
#include <unordered_map>
#include <vector>

using namespace hegadb;
using namespace hegadb::server;
using namespace hegadb::server::execution;
using namespace hegadb::server::operators;
using namespace hegadb::server::planner;
using namespace hegadb::catalog;
using namespace hegadb::protocol;
using namespace hegadb::types;

namespace {

class InMemoryTestStorageManager : public server::storage::StorageManager {
public:
    class Table : public server::storage::EncryptedTable {
    public:
        Table(std::string name, std::vector<server::storage::EncryptedBatch> batches)
            : name_(std::move(name))
            , batches_(std::move(batches))
        {
            for (auto const& b : batches_) {
                total_rows_ += b.row_count;
            }
        }

        std::string const& getName() const override { return name_; }

        std::vector<std::string> getColumnNames() const override
        {
            std::vector<std::string> names;
            if (!batches_.empty()) {
                for (auto const& [k, _] : batches_.front().columns) {
                    names.push_back(k);
                }
            }
            return names;
        }

        void open() override { idx_ = 0; }

        std::optional<server::storage::EncryptedBatch> nextBatch() override
        {
            if (idx_ >= batches_.size()) {
                return std::nullopt;
            }
            return batches_[idx_++];
        }

        void close() override {}
        size_t getRowCount() const override { return total_rows_; }

    private:
        std::string name_;
        std::vector<server::storage::EncryptedBatch> batches_;
        size_t idx_ = 0;
        size_t total_rows_ = 0;
    };

    void addTable(std::string const& name, ExecutionBatch const& exec_batch)
    {
        server::storage::EncryptedBatch sb;
        sb.row_count = exec_batch.getRowCount();
        for (auto const& col_name : exec_batch.getColumnNames()) {
            sb.columns.emplace(col_name, exec_batch.getColumn(col_name));
        }
        tables_[name] = { std::move(sb) };
    }

    std::unique_ptr<server::storage::EncryptedTable> openTable(
        std::string const& table_name) override
    {
        auto it = tables_.find(table_name);
        if (it == tables_.end()) {
            throw std::runtime_error("Table not found in test storage: " + table_name);
        }
        return std::make_unique<Table>(table_name, it->second);
    }

private:
    std::unordered_map<std::string, std::vector<server::storage::EncryptedBatch>> tables_;
};

class MockScanOperator : public Operator {
public:
    explicit MockScanOperator(std::vector<ExecutionBatch> batches)
        : batches_(std::move(batches)) {}

    explicit MockScanOperator(ExecutionBatch batch)
    {
        batches_.push_back(std::move(batch));
    }

    void open(ExecutionContext&) override { idx_ = 0; }

    std::optional<ExecutionBatch> next() override
    {
        if (idx_ >= batches_.size()) return std::nullopt;
        return batches_[idx_++];
    }

    void close() override {}

private:
    std::vector<ExecutionBatch> batches_;
    size_t idx_ = 0;
};

struct JoinExecutionOutput {
    ExecutionResult result;
    std::vector<int64_t> mask;
};

} // namespace

class JoinQueryTest : public ::testing::Test {
protected:
    static void SetUpTestSuite()
    {
        shared_crypto_context_ = std::make_shared<crypto::OpenFHEContext>();
        shared_crypto_context_->enableFeatures();

        auto bfv = shared_crypto_context_->getBFVContext();
        ASSERT_EQ(bfv->GetRingDimension(), 32768u);
        ASSERT_EQ(bfv->GetCryptoParameters()->GetPlaintextModulus(), 65537u);

        auto kp = bfv->KeyGen();
        shared_public_key_ = kp.publicKey;
        shared_secret_key_ = kp.secretKey;
        bfv->EvalMultKeyGen(shared_secret_key_);

        std::vector<int32_t> rotIdx;
        int32_t rd = static_cast<int32_t>(bfv->GetRingDimension());
        for (int32_t s = 1; s <= rd / 2; s *= 2) {
            rotIdx.push_back(s);
            rotIdx.push_back(-s);
        }
        for (int32_t s = 3; s <= 15; ++s) {
            if ((s & (s - 1)) != 0) {
                rotIdx.push_back(s);
            }
        }
        bfv->EvalRotateKeyGen(shared_secret_key_, rotIdx);
    }

    static void TearDownTestSuite()
    {
        if (shared_crypto_context_ && shared_crypto_context_->getBFVContext()) {
            auto bfv = shared_crypto_context_->getBFVContext();
            lbcrypto::CryptoContextImpl<lbcrypto::DCRTPoly>::ClearEvalMultKeys(bfv);
            lbcrypto::CryptoContextImpl<lbcrypto::DCRTPoly>::ClearEvalAutomorphismKeys(bfv);
        }
        shared_public_key_.reset();
        shared_secret_key_.reset();
        shared_crypto_context_.reset();
    }

    void SetUp() override
    {
        std::vector<ColumnSchema> student_cols = {
            { "id",    types::DataType::Integer, false, 0 },
            { "grade", types::DataType::Integer, false, 1 },
        };
        std::vector<ColumnSchema> enrollment_cols = {
            { "student_id", types::DataType::Integer, false, 0 },
            { "score",      types::DataType::Integer, false, 1 },
        };

        std::unordered_map<std::string, TableSchema> tables;
        tables.emplace("students",    TableSchema("students",    student_cols));
        tables.emplace("enrollments", TableSchema("enrollments", enrollment_cols));

        auto snapshot = std::make_shared<CatalogSnapshot const>(1, std::move(tables));
        catalog_ = std::make_shared<InMemoryCatalog>(snapshot);
        storage_ = std::make_shared<InMemoryTestStorageManager>();
    }

    static lbcrypto::CryptoContext<lbcrypto::DCRTPoly> bfvCtx()
    {
        return shared_crypto_context_->getBFVContext();
    }

    static size_t ringDim() { return bfvCtx()->GetRingDimension(); }

    static int64_t toSigned(int64_t raw)
    {
        constexpr int64_t p = 65537;
        return (raw > p / 2) ? (raw - p) : raw;
    }

    static crypto::OpenFHECiphertext encryptColumn(std::vector<int64_t> const& data)
    {
        std::vector<int64_t> vec(ringDim(), 0);
        for (size_t i = 0; i < data.size(); ++i) vec[i] = data[i];
        auto pt = bfvCtx()->MakePackedPlaintext(vec);
        auto ct = bfvCtx()->Encrypt(shared_public_key_, pt);
        return { ct, crypto::SchemeType::BFV, types::DataType::Integer };
    }

    static std::string serializeParam(int64_t threshold)
    {
        std::vector<int64_t> vec(ringDim(), threshold);
        auto pt = bfvCtx()->MakePackedPlaintext(vec);
        auto ct = bfvCtx()->Encrypt(shared_public_key_, pt);
        crypto::OpenFHECiphertext wrapper(ct, crypto::SchemeType::BFV, types::DataType::Integer);
        return wrapper.serialize();
    }

    static std::vector<int64_t> decryptSlots(
        lbcrypto::Ciphertext<lbcrypto::DCRTPoly> const& ct,
        size_t count)
    {
        lbcrypto::Plaintext pt;
        bfvCtx()->Decrypt(shared_secret_key_, ct, &pt);
        auto raw = pt->GetPackedValue();
        std::vector<int64_t> out;
        out.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            out.push_back(toSigned(raw[i]));
        }
        return out;
    }

    static std::vector<int64_t> decryptColumn(
        ExecutionBatch const& batch,
        std::string const& col_name)
    {
        return decryptSlots(batch.getColumn(col_name).getCiphertext(), batch.getRowCount());
    }

    static ExecutionBatch makeStudentBatch(
        std::vector<int64_t> const& id_vals,
        std::vector<int64_t> const& grade_vals)
    {
        ExecutionBatch b;
        b.setRowCount(id_vals.size());
        b.addColumn("id",    encryptColumn(id_vals));
        b.addColumn("grade", encryptColumn(grade_vals));
        return b;
    }

    static ExecutionBatch makeEnrollmentBatch(
        std::vector<int64_t> const& student_id_vals,
        std::vector<int64_t> const& score_vals)
    {
        ExecutionBatch b;
        b.setRowCount(student_id_vals.size());
        b.addColumn("student_id", encryptColumn(student_id_vals));
        b.addColumn("score",      encryptColumn(score_vals));
        return b;
    }

    static ExprPtr makeJoinCondition()
    {
        return std::make_shared<Expr>(planner::ComparisonExpr{
            std::make_shared<Expr>(planner::ColumnRefExpr{ "students",    "id"         }),
            operations::ComparisonOp::EQ,
            std::make_shared<Expr>(planner::ColumnRefExpr{ "enrollments", "student_id" }),
        });
    }

    static ExprPtr makeWhere(
        std::string const& col_name,
        operations::ComparisonOp op,
        uint32_t param_idx = 0,
        std::string const& table_name = "")
    {
        return std::make_shared<Expr>(planner::ComparisonExpr{
            std::make_shared<Expr>(planner::ColumnRefExpr{ table_name, col_name }),
            op,
            std::make_shared<Expr>(planner::ParameterRefExpr{ param_idx }),
        });
    }

    static ExprPtr makeAndWhere(ExprPtr left_pred, ExprPtr right_pred)
    {
        return std::make_shared<Expr>(planner::LogicalExpr{
            std::move(left_pred),
            operations::LogicalOp::AND,
            std::move(right_pred),
        });
    }

    JoinExecutionOutput runJoinQuery(
        ExecutionBatch left_batch,
        ExecutionBatch right_batch,
        ExprPtr where_pred,
        std::vector<std::pair<uint32_t, int64_t>> const& params = {})
    {
        std::unique_ptr<Operator> tree =
            std::make_unique<JoinOperator>(
                std::make_unique<MockScanOperator>(std::move(left_batch)),
                std::make_unique<MockScanOperator>(std::move(right_batch)),
                "students", "enrollments",
                makeJoinCondition());

        if (where_pred) {
            tree = std::make_unique<FilterOperator>(std::move(tree), where_pred);
        }

        tree = std::make_unique<ProjectionOperator>(
            std::move(tree), std::vector<std::string>{});

        ExecutionPlan plan;
        plan.setRoot(std::move(tree));

        ExecutionContext context(
            catalog_, storage_, shared_crypto_context_, RESULT_MODE_ROWS_AND_MASK);

        for (auto const& [idx, val] : params) {
            context.getParameters().addParameter(idx, serializeParam(val));
        }

        ExecutionEngine engine;
        auto result = engine.execute(plan, context);
        EXPECT_TRUE(result.hasMask());

        size_t row_count = result.getTotalRowCount();
        auto mask = decryptSlots(
            result.getEncryptedMask().getCiphertext().getCiphertext(), row_count);

        return { std::move(result), std::move(mask) };
    }

    static inline std::shared_ptr<crypto::OpenFHEContext> shared_crypto_context_;
    static inline lbcrypto::PublicKey<lbcrypto::DCRTPoly>  shared_public_key_;
    static inline lbcrypto::PrivateKey<lbcrypto::DCRTPoly> shared_secret_key_;

    std::shared_ptr<Catalog>                     catalog_;
    std::shared_ptr<InMemoryTestStorageManager>  storage_;
};

// =============================================================================
// 1-3  Planner tests — structural correctness
// =============================================================================

TEST_F(JoinQueryTest, PlanJoinQuerySuccessfully)
{
    QueryPlanner planner(catalog_);

    SelectStatement stmt;
    stmt.mutable_from_table()->set_table("students");

    auto* p1 = stmt.add_projections();
    p1->mutable_column_ref()->set_table("students");
    p1->mutable_column_ref()->set_column("grade");

    auto* p2 = stmt.add_projections();
    p2->mutable_column_ref()->set_table("enrollments");
    p2->mutable_column_ref()->set_column("score");

    auto* join = stmt.add_joins();
    join->mutable_right_table()->set_table("enrollments");

    auto* cond = join->mutable_condition()->mutable_comparison_expr();
    cond->set_operator_(COMPARISON_OP_EQ);
    cond->mutable_left()->mutable_column_ref()->set_table("students");
    cond->mutable_left()->mutable_column_ref()->set_column("id");
    cond->mutable_right()->mutable_column_ref()->set_table("enrollments");
    cond->mutable_right()->mutable_column_ref()->set_column("student_id");

    auto plan = planner.plan(stmt);
    EXPECT_TRUE(plan.isValid());

    auto* proj_op = dynamic_cast<ProjectionOperator*>(&plan.getRoot());
    ASSERT_NE(proj_op, nullptr);
    EXPECT_NE(proj_op->getJoinChild(), nullptr);
}

TEST_F(JoinQueryTest, PlanJoinWithWhereClause)
{
    QueryPlanner planner(catalog_);

    SelectStatement stmt;
    stmt.mutable_from_table()->set_table("students");
    stmt.add_projections()->mutable_wildcard();

    auto* join = stmt.add_joins();
    join->mutable_right_table()->set_table("enrollments");

    auto* cond = join->mutable_condition()->mutable_comparison_expr();
    cond->set_operator_(COMPARISON_OP_EQ);
    cond->mutable_left()->mutable_column_ref()->set_column("id");
    cond->mutable_right()->mutable_column_ref()->set_column("student_id");

    auto* where = stmt.mutable_where()->mutable_comparison_expr();
    where->set_operator_(COMPARISON_OP_GT);
    where->mutable_left()->mutable_column_ref()->set_column("grade");
    where->mutable_right()->mutable_parameter_ref()->set_parameter_index(0);

    auto plan = planner.plan(stmt);
    EXPECT_TRUE(plan.isValid());

    auto* proj_op = dynamic_cast<ProjectionOperator*>(&plan.getRoot());
    ASSERT_NE(proj_op, nullptr);

    auto* filter_op = proj_op->getFilterChild();
    ASSERT_NE(filter_op, nullptr);
    EXPECT_NE(dynamic_cast<JoinOperator*>(filter_op->getChild()), nullptr);
}

TEST_F(JoinQueryTest, PlanJoinThrowsOnNonExistentTable)
{
    QueryPlanner planner(catalog_);

    SelectStatement stmt;
    stmt.mutable_from_table()->set_table("students");
    stmt.add_projections()->mutable_wildcard();

    auto* join = stmt.add_joins();
    join->mutable_right_table()->set_table("ghost_table");

    EXPECT_THROW(planner.plan(stmt), std::runtime_error);
}

// =============================================================================
// 4.  Extract & Broadcast unit verification across all N = 32768 slots
// =============================================================================

TEST_F(JoinQueryTest, ExtractAndBroadcast_ReplicatesSlotsAcrossFullRing)
{
    auto ctx = bfvCtx();
    auto col_ct = encryptColumn({ 10, -42, 0, 127, -128 }).getCiphertext();

    auto make_basis = [&](size_t idx) {
        std::vector<int64_t> b(ringDim(), 0);
        b[idx] = 1;
        return ctx->MakePackedPlaintext(b);
    };

    for (auto [slot, expected] : std::vector<std::pair<size_t, int64_t>>{
             { 0, 10 }, { 1, -42 }, { 3, 127 }, { 4, -128 } }) {
        auto bcast = JoinOperator::extractAndBroadcast(col_ct, slot, make_basis(slot), ctx);
        lbcrypto::Plaintext pt;
        ctx->Decrypt(shared_secret_key_, bcast, &pt);
        auto vals = pt->GetPackedValue();
        EXPECT_EQ(toSigned(vals[0]), expected);
        EXPECT_EQ(toSigned(vals[1]), expected);
        EXPECT_EQ(toSigned(vals[16384]), expected);
        EXPECT_EQ(toSigned(vals[32767]), expected);
    }
}

// =============================================================================
// 5-9.  Fact-A / Reference-B JoinOperator correctness
// =============================================================================

TEST_F(JoinQueryTest, Join_LargerLeftIsFactTable_MaterializesMatchedColsAndMask)
{
    // Fact Table A = students (4 rows), Reference Table B = enrollments (2 rows)
    auto out = runJoinQuery(
        makeStudentBatch(    { 10, 20, 30, 40 }, { 90, 70, 85, 60 }),
        makeEnrollmentBatch( { 20, 40 },         { 55, 99 }),
        nullptr);

    ASSERT_EQ(out.result.getTotalRowCount(), 4u);
    ASSERT_EQ(out.mask, (std::vector<int64_t>{ 0, 1, 0, 1 }));

    auto const& batch = out.result.getBatches().front();
    EXPECT_EQ(decryptColumn(batch, "students.grade"), (std::vector<int64_t>{ 90, 70, 85, 60 }));
    EXPECT_EQ(decryptColumn(batch, "enrollments.score"), (std::vector<int64_t>{ 0, 55, 0, 99 }));
}

TEST_F(JoinQueryTest, Join_LargerRightIsFactTable_DynamicOrdering)
{
    // Reference Table B = students (2 rows), Fact Table A = enrollments (4 rows)
    auto out = runJoinQuery(
        makeStudentBatch(    { 10, 20 },         { 90, 70 }),
        makeEnrollmentBatch( { 10, 30, 20, 10 }, { 50, 60, 80, 95 }),
        nullptr);

    ASSERT_EQ(out.result.getTotalRowCount(), 4u);
    ASSERT_EQ(out.mask, (std::vector<int64_t>{ 1, 0, 1, 1 }));

    auto const& batch = out.result.getBatches().front();
    EXPECT_EQ(decryptColumn(batch, "enrollments.score"), (std::vector<int64_t>{ 50, 60, 80, 95 }));
    EXPECT_EQ(decryptColumn(batch, "students.grade"),    (std::vector<int64_t>{ 90, 0, 70, 90 }));
}

TEST_F(JoinQueryTest, Join_AllZeroMaskWhenNoRowsMatch)
{
    auto out = runJoinQuery(
        makeStudentBatch(    { 1, 2, 3 }, { 90, 70, 80 }),
        makeEnrollmentBatch( { 4, 5 },    { 50, 80 }),
        nullptr);

    ASSERT_EQ(out.result.getTotalRowCount(), 3u);
    EXPECT_EQ(out.mask, (std::vector<int64_t>{ 0, 0, 0 }));
    EXPECT_EQ(decryptColumn(out.result.getBatches().front(), "enrollments.score"),
              (std::vector<int64_t>{ 0, 0, 0 }));
}

TEST_F(JoinQueryTest, Join_PreservesNegativeAndZeroValuesViaRowsAndMask)
{
    // Keys and payloads use full [-128, 127] range, including real 0 payloads.
    // Unmatched slot 3 also yields 0 in score, but mask[3] == 0 distinguishes it from slot 1 (mask[1] == 1).
    auto out = runJoinQuery(
        makeStudentBatch(    { -128, -1, 127, 50 }, { -10, 0, 127, 40 }),
        makeEnrollmentBatch( { -128, -1, 127 },     { -128, 0, 127 }),
        nullptr);

    ASSERT_EQ(out.result.getTotalRowCount(), 4u);
    EXPECT_EQ(out.mask, (std::vector<int64_t>{ 1, 1, 1, 0 }));

    auto const& batch = out.result.getBatches().front();
    EXPECT_EQ(decryptColumn(batch, "students.grade"),    (std::vector<int64_t>{ -10, 0, 127, 40 }));
    EXPECT_EQ(decryptColumn(batch, "enrollments.score"), (std::vector<int64_t>{ -128, 0, 127, 0 }));
}

TEST_F(JoinQueryTest, Join_BatchHasQualifiedAndUnqualifiedColumns)
{
    auto left_scan  = std::make_unique<MockScanOperator>(
        makeStudentBatch({ 10, 20, 30 }, { 90, 70, 60 }));
    auto right_scan = std::make_unique<MockScanOperator>(
        makeEnrollmentBatch({ 10, 20 }, { 50, 80 }));

    JoinOperator join_op(
        std::move(left_scan), std::move(right_scan),
        "students", "enrollments",
        makeJoinCondition());

    ExecutionContext ctx(catalog_, storage_, shared_crypto_context_, RESULT_MODE_ROWS_AND_MASK);
    join_op.open(ctx);
    auto batch_opt = join_op.next();
    ASSERT_TRUE(batch_opt.has_value());
    auto& b = *batch_opt;

    EXPECT_TRUE(b.hasColumn("students.id"));
    EXPECT_TRUE(b.hasColumn("students.grade"));
    EXPECT_TRUE(b.hasColumn("enrollments.student_id"));
    EXPECT_TRUE(b.hasColumn("enrollments.score"));
    EXPECT_TRUE(b.hasColumn("id"));
    EXPECT_TRUE(b.hasColumn("grade"));
    EXPECT_TRUE(b.hasColumn("student_id"));
    EXPECT_TRUE(b.hasColumn("score"));

    EXPECT_FALSE(join_op.next().has_value());
    join_op.close();
}

// =============================================================================
// 10-15.  Join + WHERE pushdown (A-side, B-side, compound AND/LT/GT/EQ)
// =============================================================================

TEST_F(JoinQueryTest, Join_WhereOnFactTable)
{
    auto out = runJoinQuery(
        makeStudentBatch(    { 10, 20, 30 }, { 90, 70, 95 }),
        makeEnrollmentBatch( { 10, 20 },     { 50, 80 }),
        makeWhere("grade", operations::ComparisonOp::GT, 0),
        { { 0, 80 } });

    // Joins match slots 0 (id=10, grade=90>80 -> 1) and 1 (id=20, grade=70>80 -> 0)
    EXPECT_EQ(out.mask, (std::vector<int64_t>{ 1, 0, 0 }));
    EXPECT_EQ(decryptColumn(out.result.getBatches().front(), "enrollments.score"),
              (std::vector<int64_t>{ 50, 80, 0 }));
}

TEST_F(JoinQueryTest, Join_WhereOnReferenceTable)
{
    auto out = runJoinQuery(
        makeStudentBatch(    { 10, 20, 30 }, { 90, 70, 85 }),
        makeEnrollmentBatch( { 10, 20 },     { 50, 80 }),
        makeWhere("score", operations::ComparisonOp::GT, 0),
        { { 0, 60 } });

    // Only enrollment (20, score=80 > 60) survives reference-side filter
    EXPECT_EQ(out.mask, (std::vector<int64_t>{ 0, 1, 0 }));
    EXPECT_EQ(decryptColumn(out.result.getBatches().front(), "enrollments.score"),
              (std::vector<int64_t>{ 0, 80, 0 }));
}

TEST_F(JoinQueryTest, Join_WhereCompoundAndOnBothTables)
{
    // Both tables have 3 rows vs 2 rows, test A-side + B-side AND split within depth 20
    ExprPtr grade_gt_80 = makeWhere("grade", operations::ComparisonOp::GT, 0);
    ExprPtr score_gt_60 = makeWhere("score", operations::ComparisonOp::GT, 1);
    ExprPtr compound    = makeAndWhere(grade_gt_80, score_gt_60);

    auto out = runJoinQuery(
        makeStudentBatch(    { 10, 20, 30 }, { 90, 70, 88 }),
        makeEnrollmentBatch( { 10, 30 },     { 50, 80 }),
        compound,
        { { 0, 80 }, { 1, 60 } });

    // slot 0: id=10 matched sid=10, grade=90>80, but score=50<=60 -> 0
    // slot 1: id=20 no match -> 0
    // slot 2: id=30 matched sid=30, grade=88>80 AND score=80>60 -> 1
    EXPECT_EQ(out.mask, (std::vector<int64_t>{ 0, 0, 1 }));
}

TEST_F(JoinQueryTest, Join_WhereCompoundAndChainWithRangeAndEq)
{
    // Exercises depth-20 margin: Join EQ (16) + LT/GT/EQ AND chain on Fact Table A
    ExprPtr p1 = makeWhere("grade", operations::ComparisonOp::GT, 0);
    ExprPtr p2 = makeWhere("grade", operations::ComparisonOp::LT, 1);
    ExprPtr p3 = makeWhere("id",    operations::ComparisonOp::EQ, 2);
    ExprPtr compound = makeAndWhere(makeAndWhere(p1, p2), p3);

    auto out = runJoinQuery(
        makeStudentBatch(    { 10, 20, 30, 40 }, { 90, 75, 110, 40 }),
        makeEnrollmentBatch( { 10, 20, 30 },     { 50, 80, 90 }),
        compound,
        { { 0, 50 }, { 1, 100 }, { 2, 20 } });

    EXPECT_EQ(out.mask, (std::vector<int64_t>{ 0, 1, 0, 0 }));
}

TEST_F(JoinQueryTest, Join_WhereEliminatesAllMatches)
{
    auto out = runJoinQuery(
        makeStudentBatch(    { 10, 20, 30 }, { 90, 70, 60 }),
        makeEnrollmentBatch( { 10, 20 },     { 50, 80 }),
        makeWhere("grade", operations::ComparisonOp::GT, 0),
        { { 0, 100 } });

    EXPECT_EQ(out.mask, (std::vector<int64_t>{ 0, 0, 0 }));
}

TEST_F(JoinQueryTest, Join_WherePreservesAllMatches)
{
    auto out = runJoinQuery(
        makeStudentBatch(    { 10, 20, 30 }, { 90, 70, 60 }),
        makeEnrollmentBatch( { 10, 20 },     { 50, 80 }),
        makeWhere("grade", operations::ComparisonOp::GT, 0),
        { { 0, 50 } });

    EXPECT_EQ(out.mask, (std::vector<int64_t>{ 1, 1, 0 }));
}

// =============================================================================
// 16.  QueryExecutor end-to-end JOIN + WHERE execution
// =============================================================================

TEST_F(JoinQueryTest, QueryExecutor_ExecutesJoinWithWhereEndToEnd)
{
    storage_->addTable("students",    makeStudentBatch(    { 10, 20, 30 }, { 90, 70, 88 }));
    storage_->addTable("enrollments", makeEnrollmentBatch( { 10, 30 },     { 50, 80 }));

    ExecuteQuery req;
    req.mutable_protocol_version()->set_major(1);
    req.mutable_protocol_version()->set_minor(0);
    req.mutable_request_id()->set_value("join-e2e-001");
    req.set_result_mode(RESULT_MODE_ROWS_AND_MASK);

    auto* sel = req.mutable_statement()->mutable_select_statement();
    sel->mutable_from_table()->set_table("students");
    auto* p1 = sel->add_projections();
    p1->mutable_column_ref()->set_table("students");
    p1->mutable_column_ref()->set_column("grade");
    auto* p2 = sel->add_projections();
    p2->mutable_column_ref()->set_table("enrollments");
    p2->mutable_column_ref()->set_column("score");

    auto* join = sel->add_joins();
    join->mutable_right_table()->set_table("enrollments");
    auto* cond = join->mutable_condition()->mutable_comparison_expr();
    cond->set_operator_(COMPARISON_OP_EQ);
    cond->mutable_left()->mutable_column_ref()->set_table("students");
    cond->mutable_left()->mutable_column_ref()->set_column("id");
    cond->mutable_right()->mutable_column_ref()->set_table("enrollments");
    cond->mutable_right()->mutable_column_ref()->set_column("student_id");

    // WHERE students.grade > $0 AND enrollments.score > $1
    auto* w_and = sel->mutable_where()->mutable_logical_expr();
    w_and->set_operator_(LOGICAL_OP_AND);
    auto* wl = w_and->mutable_left()->mutable_comparison_expr();
    wl->set_operator_(COMPARISON_OP_GT);
    wl->mutable_left()->mutable_column_ref()->set_table("students");
    wl->mutable_left()->mutable_column_ref()->set_column("grade");
    wl->mutable_right()->mutable_parameter_ref()->set_parameter_index(0);
    auto* wr = w_and->mutable_right()->mutable_comparison_expr();
    wr->set_operator_(COMPARISON_OP_GT);
    wr->mutable_left()->mutable_column_ref()->set_table("enrollments");
    wr->mutable_left()->mutable_column_ref()->set_column("score");
    wr->mutable_right()->mutable_parameter_ref()->set_parameter_index(1);

    auto* param0 = req.add_parameters();
    param0->set_index(0);
    param0->set_ciphertext(serializeParam(80));
    auto* param1 = req.add_parameters();
    param1->set_index(1);
    param1->set_ciphertext(serializeParam(60));

    QueryExecutor executor(catalog_, storage_, shared_crypto_context_);
    auto result = executor.execute(req);

    ASSERT_EQ(result.getResultMode(), RESULT_MODE_ROWS_AND_MASK);
    ASSERT_EQ(result.getTotalRowCount(), 3u);
    ASSERT_TRUE(result.hasMask());

    auto mask = decryptSlots(
        result.getEncryptedMask().getCiphertext().getCiphertext(), 3);
    EXPECT_EQ(mask, (std::vector<int64_t>{ 0, 0, 1 }));

    auto const& batch = result.getBatches().front();
    EXPECT_EQ(decryptColumn(batch, "students.grade"),    (std::vector<int64_t>{ 90, 70, 88 }));
    EXPECT_EQ(decryptColumn(batch, "enrollments.score"), (std::vector<int64_t>{ 0, 0, 80 }));
}
