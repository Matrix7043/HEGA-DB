// Step 9 tests: Plan, validate, buildOperatorTree, and the engine facade
// (execute(Plan), executeStreaming). Written by Claude; see
// docs/interface.md -> "Plans and the engine facade".

#include "fixtures.h"
#include "operator_helpers.h"

#include <hegadb/plaintext_query_engine/Engine.h>
#include <hegadb/plaintext_query_engine/Evaluate.h>
#include <hegadb/plaintext_query_engine/Execute.h>
#include <hegadb/plaintext_query_engine/Expr.h>
#include <hegadb/plaintext_query_engine/FilterOperator.h>
#include <hegadb/plaintext_query_engine/HashJoinOperator.h>
#include <hegadb/plaintext_query_engine/Mask.h>
#include <hegadb/plaintext_query_engine/Operator.h>
#include <hegadb/plaintext_query_engine/Plan.h>
#include <hegadb/plaintext_query_engine/PlanBuilder.h>
#include <hegadb/plaintext_query_engine/ProjectionOperator.h>
#include <hegadb/plaintext_query_engine/Result.h>
#include <hegadb/plaintext_query_engine/ScanOperator.h>
#include <hegadb/plaintext_query_engine/Schema.h>
#include <hegadb/plaintext_query_engine/Status.h>
#include <hegadb/plaintext_query_engine/Table.h>
#include <hegadb/plaintext_query_engine/Value.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using hegadb::plaintext::andExpr;
using hegadb::plaintext::BatchSink;
using hegadb::plaintext::buildOperatorTree;
using hegadb::plaintext::clone;
using hegadb::plaintext::cmp;
using hegadb::plaintext::col;
using hegadb::plaintext::ColumnRef;
using hegadb::plaintext::ComparisonOp;
using hegadb::plaintext::DataType;
using hegadb::plaintext::evaluate;
using hegadb::plaintext::execute;
using hegadb::plaintext::executeStreaming;
using hegadb::plaintext::Expr;
using hegadb::plaintext::FilterOperator;
using hegadb::plaintext::HashJoinOperator;
using hegadb::plaintext::JoinInput;
using hegadb::plaintext::JoinSpec;
using hegadb::plaintext::kDefaultBatchSize;
using hegadb::plaintext::lit;
using hegadb::plaintext::Literal;
using hegadb::plaintext::Mask;
using hegadb::plaintext::Not;
using hegadb::plaintext::notExpr;
using hegadb::plaintext::Operator;
using hegadb::plaintext::orExpr;
using hegadb::plaintext::Plan;
using hegadb::plaintext::ProjectionOperator;
using hegadb::plaintext::Result;
using hegadb::plaintext::Row;
using hegadb::plaintext::ScanOperator;
using hegadb::plaintext::Status;
using hegadb::plaintext::StatusCode;
using hegadb::plaintext::Table;
using hegadb::plaintext::validate;
using hegadb::plaintext::Value;
using hegadb::plaintext::test_support::columnValues;
using hegadb::plaintext::fixtures::employeesTable;
using hegadb::plaintext::test_support::ints;
using hegadb::plaintext::fixtures::kEmployeesRows;
using hegadb::plaintext::fixtures::kOrdersRows;
using hegadb::plaintext::fixtures::ordersTable;
using hegadb::plaintext::fixtures::peopleTable;
using hegadb::plaintext::fixtures::reportEmployeesTable;
using hegadb::plaintext::fixtures::usersTable;

// ---------------------------------------------------------------------------
// Compile-time contract
// ---------------------------------------------------------------------------

// The tree's scans keep references into plan.tables, so building from a
// temporary Plan would dangle as soon as the statement ends. Like
// ScanOperator(Table&&, …), that overload must be deleted.
template<typename P>
concept CanBuildFrom = requires(P&& plan) { buildOperatorTree(std::forward<P>(plan)); };
static_assert(CanBuildFrom<Plan const&>, "buildOperatorTree(Plan const&) must exist");
static_assert(CanBuildFrom<Plan&>, "buildOperatorTree must accept a named Plan");
static_assert(!CanBuildFrom<Plan>,
    "buildOperatorTree(Plan&&) must be deleted: the tree refers into the plan's tables");

static_assert(std::is_same_v<BatchSink, std::function<Status(Table const&)>>,
    "BatchSink must be std::function<Status(Table const&)>");

namespace {

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

// A plan over one table, with no filter: the table is stored under its name.
Plan planOver(Table table)
{
    Plan plan;
    std::string name = table.name();
    plan.tables.emplace(std::move(name), std::move(table));
    return plan;
}

// users JOIN orders ON users.id = orders.user_id, no filters, SELECT *.
Plan usersJoinOrders()
{
    Plan plan;
    plan.tables.emplace("users", usersTable());
    plan.tables.emplace("orders", ordersTable());
    plan.join = JoinSpec { "users", "id", "orders", "user_id" };
    return plan;
}

std::vector<std::string> columnNames(Table const& table)
{
    std::vector<std::string> names;
    for (std::size_t i = 0; i < table.schema().size(); ++i) {
        names.push_back(table.schema().column(i).name);
    }
    return names;
}

// Same column names, types and rows, in the same order. The table names
// may differ.
void expectSameTable(Table const& actual, Table const& expected)
{
    ASSERT_EQ(columnNames(actual), columnNames(expected));
    for (std::size_t i = 0; i < expected.schema().size(); ++i) {
        EXPECT_EQ(actual.schema().column(i).type, expected.schema().column(i).type)
            << "column " << expected.schema().column(i).name;
    }
    ASSERT_EQ(actual.rowCount(), expected.rowCount());
    for (std::size_t r = 0; r < expected.rowCount(); ++r) {
        EXPECT_EQ(actual.row(r), expected.row(r)) << "row " << r;
    }
}

Table runOk(Plan const& plan)
{
    Result<Table> result = execute(plan);
    EXPECT_TRUE(result.ok()) << result.status().message();
    if (!result.ok()) {
        return Table { "failed", {} };
    }
    return result.value();
}

Table runTreeOk(Operator& root)
{
    Result<Table> result = execute(root);
    EXPECT_TRUE(result.ok()) << result.status().message();
    if (!result.ok()) {
        return Table { "failed", {} };
    }
    return result.value();
}

// A single-table query from steps 5 and 6, run two ways: as a Plan, and as
// the operator tree those steps built by hand. Both must give the same table.
void expectPlanMatchesHandBuiltTree(Table const& table, std::function<Expr()> const& predicate,
    std::vector<std::string> const& projection)
{
    Plan plan = planOver(table);
    plan.predicates.emplace(table.name(), predicate());
    plan.projection = projection;
    Table const fromPlan = runOk(plan);

    std::unique_ptr<Operator> tree = std::make_unique<ScanOperator>(table, 4);
    tree = std::make_unique<FilterOperator>(std::move(tree), predicate());
    tree = std::make_unique<ProjectionOperator>(std::move(tree),
        projection.empty() ? std::vector<std::string> { "*" } : projection);
    Table const fromTree = runTreeOk(*tree);

    expectSameTable(fromPlan, fromTree);
}

std::vector<Value> idsOf(Table const& table, std::string const& column = "id")
{
    return columnValues(table, column);
}

Status validateStatus(Plan const& plan)
{
    return validate(plan);
}

bool contains(std::string const& text, std::string const& part)
{
    return text.find(part) != std::string::npos;
}

// Collects what executeStreaming hands to its sink.
struct Collected {
    std::vector<std::vector<std::string>> schemas;
    std::vector<std::size_t> batchSizes;
    std::vector<Row> rows;
};

BatchSink collectInto(Collected& out)
{
    return [&out](Table const& batch) -> Status {
        out.schemas.push_back(columnNames(batch));
        out.batchSizes.push_back(batch.rowCount());
        for (std::size_t r = 0; r < batch.rowCount(); ++r) {
            out.rows.push_back(batch.row(r));
        }
        return Status { };
    };
}

std::vector<Row> rowsOf(Table const& table)
{
    std::vector<Row> rows;
    for (std::size_t r = 0; r < table.rowCount(); ++r) {
        rows.push_back(table.row(r));
    }
    return rows;
}

Mask maskOf(Expr const& predicate, Table const& table)
{
    Result<Mask> mask = evaluate(predicate, table);
    EXPECT_TRUE(mask.ok()) << mask.status().message();
    return mask.ok() ? mask.value() : Mask(table.rowCount(), 0);
}

} // namespace

// ===========================================================================
// clone(Expr): Plan const& can't give its predicates away, so the builder
// hands FilterOperator a deep copy.
// ===========================================================================

TEST(ExprCloneTest, CloneEvaluatesLikeTheOriginal)
{
    Table const employees = employeesTable();
    Expr const original = orExpr(
        andExpr(cmp(ComparisonOp::GTE, col("age"), lit(30)), cmp(ComparisonOp::EQ, col("dept"), lit("Sales"))),
        notExpr(cmp(ComparisonOp::LT, col("employees", "salary"), lit(100000))));
    Expr const copy = clone(original);

    Result<Mask> a = evaluate(original, employees);
    Result<Mask> b = evaluate(copy, employees);
    ASSERT_TRUE(a.ok()) << a.status().message();
    ASSERT_TRUE(b.ok()) << b.status().message();
    EXPECT_EQ(b.value(), a.value());
}

TEST(ExprCloneTest, CloneOutlivesTheOriginal)
{
    Table const employees = employeesTable();
    std::optional<Expr> original { cmp(ComparisonOp::EQ, col("dept"), lit("Engineering")) };
    Expr const copy = clone(*original);
    original.reset(); // the original tree is freed: the copy must own its own nodes

    Result<Mask> mask = evaluate(copy, employees);
    ASSERT_TRUE(mask.ok()) << mask.status().message();
    EXPECT_EQ(mask.value(), (Mask { 1, 0, 1, 0, 1, 0, 0, 0, 0, 1 }));
}

TEST(ExprCloneTest, CloneKeepsQualifiersAndLiteralValues)
{
    Expr const original = cmp(ComparisonOp::NEQ, col("employees", "dept"), lit("Sales"));
    Expr const copy = clone(original);

    auto const& comparison = std::get<hegadb::plaintext::Comparison>(copy.node);
    EXPECT_EQ(comparison.op, ComparisonOp::NEQ);
    ASSERT_NE(comparison.left, nullptr);
    ASSERT_NE(comparison.right, nullptr);
    auto const& column = std::get<ColumnRef>(comparison.left->node);
    EXPECT_EQ(column.table, std::optional<std::string> { "employees" });
    EXPECT_EQ(column.name, "dept");
    EXPECT_EQ(std::get<Literal>(comparison.right->node).value, Value { std::string { "Sales" } });

    // A deep copy: new nodes, not shared ones.
    auto const& originalComparison = std::get<hegadb::plaintext::Comparison>(original.node);
    EXPECT_NE(comparison.left.get(), originalComparison.left.get());
    EXPECT_NE(comparison.right.get(), originalComparison.right.get());
}

TEST(ExprCloneTest, CloneKeepsANullChildInsteadOfCrashing)
{
    // The builders never make this, but a tree from elsewhere might.
    Expr const broken { Not { nullptr } };
    Expr const copy = clone(broken);

    ASSERT_TRUE(std::holds_alternative<Not>(copy.node));
    EXPECT_EQ(std::get<Not>(copy.node).child, nullptr);
    Result<Mask> mask = evaluate(copy, employeesTable());
    ASSERT_FALSE(mask.ok());
    EXPECT_EQ(mask.status().code(), StatusCode::InvalidArgument);
}

// ===========================================================================
// Every query from steps 5 to 7, as a Plan, gives the same rows as the tree
// those steps built by hand.
// ===========================================================================

TEST(PlanQueryTest, DeptIsEngineering)
{
    Table const employees = employeesTable();
    auto const predicate = [] { return cmp(ComparisonOp::EQ, col("dept"), lit("Engineering")); };
    expectPlanMatchesHandBuiltTree(employees, predicate, {});

    Plan plan = planOver(employees);
    plan.predicates.emplace("employees", predicate());
    EXPECT_EQ(idsOf(runOk(plan)), ints({ 1, 3, 5, 10 }));
}

TEST(PlanQueryTest, DeptIsSales)
{
    Table const employees = employeesTable();
    expectPlanMatchesHandBuiltTree(employees, [] { return cmp(ComparisonOp::EQ, col("dept"), lit("Sales")); }, {});
}

TEST(PlanQueryTest, AgeOver30)
{
    Table const employees = employeesTable();
    auto const predicate = [] { return cmp(ComparisonOp::GT, col("age"), lit(30)); };
    expectPlanMatchesHandBuiltTree(employees, predicate, {});

    Plan plan = planOver(employees);
    plan.predicates.emplace("employees", predicate());
    EXPECT_EQ(idsOf(runOk(plan)), ints({ 1, 3, 5, 6, 7, 10 }));
}

TEST(PlanQueryTest, AgeIs30)
{
    Table const employees = employeesTable();
    expectPlanMatchesHandBuiltTree(employees, [] { return cmp(ComparisonOp::EQ, col("age"), lit(30)); }, {});
}

TEST(PlanQueryTest, FloatColumnAgainstIntegerLiteral)
{
    Table const employees = employeesTable();
    auto const predicate = [] { return cmp(ComparisonOp::GTE, col("salary"), lit(100000)); };
    expectPlanMatchesHandBuiltTree(employees, predicate, {});

    Plan plan = planOver(employees);
    plan.predicates.emplace("employees", predicate());
    EXPECT_EQ(idsOf(runOk(plan)), ints({ 3, 7 }));
}

TEST(PlanQueryTest, NonWholeSalary)
{
    Table const employees = employeesTable();
    expectPlanMatchesHandBuiltTree(employees, [] { return cmp(ComparisonOp::EQ, col("salary"), lit(51000.5)); }, {});
}

TEST(PlanQueryTest, ReportTable42Range)
{
    Table const report = reportEmployeesTable();
    auto const predicate = [] {
        return andExpr(cmp(ComparisonOp::GTE, col("age"), lit(30)), cmp(ComparisonOp::LTE, col("age"), lit(40)));
    };
    expectPlanMatchesHandBuiltTree(report, predicate, { "id", "age" });

    Plan plan = planOver(report);
    plan.predicates.emplace("employees", predicate());
    EXPECT_EQ(idsOf(runOk(plan)), ints({ 2, 3, 6, 10 }));
}

TEST(PlanQueryTest, NotOfTheReportRange)
{
    Table const report = reportEmployeesTable();
    expectPlanMatchesHandBuiltTree(report,
        [] {
            return notExpr(andExpr(
                cmp(ComparisonOp::GTE, col("age"), lit(30)), cmp(ComparisonOp::LTE, col("age"), lit(40))));
        },
        {});
}

TEST(PlanQueryTest, QualifiedColumnInAPredicate)
{
    Table const employees = employeesTable();
    expectPlanMatchesHandBuiltTree(
        employees, [] { return cmp(ComparisonOp::GT, col("employees", "age"), lit(30)); }, {});
}

TEST(PlanQueryTest, ProjectionKeepsAndOrdersColumns)
{
    Table const employees = employeesTable();
    auto const predicate = [] { return cmp(ComparisonOp::GT, col("age"), lit(30)); };
    expectPlanMatchesHandBuiltTree(employees, predicate, { "dept", "id" });

    Plan plan = planOver(employees);
    plan.predicates.emplace("employees", predicate());
    plan.projection = { "dept", "id" };
    EXPECT_EQ(columnNames(runOk(plan)), (std::vector<std::string> { "dept", "id" }));
}

TEST(PlanQueryTest, StarAndEmptyProjectionAreTheSame)
{
    Plan star = planOver(employeesTable());
    star.projection = { "*" };
    Plan empty = planOver(employeesTable());

    Table const a = runOk(star);
    Table const b = runOk(empty);
    expectSameTable(a, b);
    EXPECT_EQ(columnNames(a), (std::vector<std::string> { "id", "age", "salary", "dept" }));
    EXPECT_EQ(a.rowCount(), kEmployeesRows);
}

TEST(PlanQueryTest, NoFilterGivesTheWholeTable)
{
    Table const employees = employeesTable();
    Table const result = runOk(planOver(employees));
    EXPECT_EQ(rowsOf(result), rowsOf(employees));
}

TEST(PlanQueryTest, NullsFollowThreeValuedLogic)
{
    Table const people = peopleTable();
    auto const predicate = [] { return notExpr(cmp(ComparisonOp::GT, col("age"), lit(30))); };
    expectPlanMatchesHandBuiltTree(people, predicate, {});

    Plan plan = planOver(people);
    plan.predicates.emplace("people", predicate());
    EXPECT_EQ(idsOf(runOk(plan)), ints({ 1 }));
}

TEST(PlanQueryTest, UsersJoinOrders)
{
    Table const users = usersTable();
    Table const orders = ordersTable();
    HashJoinOperator tree { JoinInput { std::make_unique<ScanOperator>(users, 4), "users", "id" },
        JoinInput { std::make_unique<ScanOperator>(orders, 4), "orders", "user_id" } };

    Table const fromPlan = runOk(usersJoinOrders());
    expectSameTable(fromPlan, runTreeOk(tree));
    EXPECT_EQ(fromPlan.rowCount(), 5u);
    EXPECT_EQ(columnNames(fromPlan),
        (std::vector<std::string> { "users.id", "users.name", "users.active", "orders.id", "orders.user_id",
            "orders.amount" }));
}

TEST(PlanQueryTest, JoinAfterAPredicateOnTheLeftTable)
{
    Table const users = usersTable();
    Table const orders = ordersTable();
    auto const predicate = [] { return cmp(ComparisonOp::EQ, col("active"), lit(true)); };
    HashJoinOperator tree {
        JoinInput { std::make_unique<FilterOperator>(std::make_unique<ScanOperator>(users, 4), predicate()), "users",
            "id" },
        JoinInput { std::make_unique<ScanOperator>(orders, 4), "orders", "user_id" }
    };

    Plan plan = usersJoinOrders();
    plan.predicates.emplace("users", predicate());
    Table const fromPlan = runOk(plan);
    expectSameTable(fromPlan, runTreeOk(tree));
    // alice and carol have two orders each; bob is inactive, dave has none.
    EXPECT_EQ(idsOf(fromPlan, "orders.id"), ints({ 101, 102, 103, 105 }));
}

TEST(PlanQueryTest, ProjectionAboveAJoin)
{
    Table const users = usersTable();
    Table const orders = ordersTable();
    std::vector<std::string> const names { "orders.id", "users.name" };
    ProjectionOperator tree {
        std::make_unique<HashJoinOperator>(JoinInput { std::make_unique<ScanOperator>(users, 4), "users", "id" },
            JoinInput { std::make_unique<ScanOperator>(orders, 4), "orders", "user_id" }),
        names
    };

    Plan plan = usersJoinOrders();
    plan.projection = names;
    Table const fromPlan = runOk(plan);
    expectSameTable(fromPlan, runTreeOk(tree));
    EXPECT_EQ(columnNames(fromPlan), names);
}

TEST(PlanQueryTest, JoinWithPredicatesOnBothSides)
{
    Plan plan = usersJoinOrders();
    plan.predicates.emplace("users", cmp(ComparisonOp::EQ, col("active"), lit(true)));
    plan.predicates.emplace("orders", cmp(ComparisonOp::GT, col("amount"), lit(30)));
    plan.projection = { "users.name", "orders.amount" };

    Table const result = runOk(plan);
    // active users: alice, carol, dave. Orders over 30: 102 (alice), 104 (bob), 105 (carol).
    EXPECT_EQ(columnValues(result, "users.name"),
        (std::vector<Value> { Value { std::string { "alice" } }, Value { std::string { "carol" } } }));
    EXPECT_EQ(columnValues(result, "orders.amount"), (std::vector<Value> { Value { 100.0 }, Value { 42.0 } }));
}

TEST(PlanQueryTest, ResultDoesNotDependOnBatchSize)
{
    Plan reference = usersJoinOrders();
    reference.predicates.emplace("orders", cmp(ComparisonOp::LT, col("amount"), lit(50)));
    Table const expected = runOk(reference);

    for (std::size_t batchSize : { std::size_t { 1 }, std::size_t { 2 }, std::size_t { 3 }, kDefaultBatchSize }) {
        Plan plan = usersJoinOrders();
        plan.predicates.emplace("orders", cmp(ComparisonOp::LT, col("amount"), lit(50)));
        plan.batchSize = batchSize;
        SCOPED_TRACE("batchSize " + std::to_string(batchSize));
        expectSameTable(runOk(plan), expected);
    }
}

TEST(PlanQueryTest, ResultTableIsNamedResult)
{
    EXPECT_EQ(runOk(planOver(employeesTable())).name(), "result");
}

TEST(PlanQueryTest, NoRowPassingGivesAnEmptyTableWithTheSchema)
{
    Plan plan = usersJoinOrders();
    plan.predicates.emplace("orders", cmp(ComparisonOp::GT, col("amount"), lit(1000)));
    Table const result = runOk(plan);
    EXPECT_EQ(result.rowCount(), 0u);
    EXPECT_EQ(result.schema().size(), 6u);
}

TEST(PlanQueryTest, SamePlanRunsTwiceWithTheSameResult)
{
    // execute takes Plan const&: predicates are copied into the tree, not
    // moved out of the plan, so a second run still has them.
    Plan plan = usersJoinOrders();
    plan.predicates.emplace("users", cmp(ComparisonOp::EQ, col("active"), lit(true)));
    Table const first = runOk(plan);
    Table const second = runOk(plan);
    expectSameTable(second, first);
    EXPECT_EQ(first.rowCount(), 4u);
}

// ===========================================================================
// Masks: how decrypted filter results from the server enter the engine.
// ===========================================================================

TEST(PlanMaskTest, MaskOnOrdersMatchesThePredicateJoin)
{
    // amount > 50 holds for orders 102 and 104 only.
    Plan withMask = usersJoinOrders();
    withMask.masks.emplace("orders", Mask { 0, 1, 0, 1, 0, 0 });

    Plan withPredicate = usersJoinOrders();
    withPredicate.predicates.emplace("orders", cmp(ComparisonOp::GT, col("amount"), lit(50)));

    Table const fromMask = runOk(withMask);
    expectSameTable(fromMask, runOk(withPredicate));
    EXPECT_EQ(idsOf(fromMask, "orders.id"), ints({ 102, 104 }));
    EXPECT_EQ(columnValues(fromMask, "users.name"),
        (std::vector<Value> { Value { std::string { "alice" } }, Value { std::string { "bob" } } }));
}

TEST(PlanMaskTest, MaskOnASingleTableMatchesThePredicate)
{
    Table const employees = employeesTable();
    auto const predicate = [] { return cmp(ComparisonOp::EQ, col("dept"), lit("Engineering")); };

    Plan withMask = planOver(employees);
    withMask.masks.emplace("employees", maskOf(predicate(), employees));
    Plan withPredicate = planOver(employees);
    withPredicate.predicates.emplace("employees", predicate());

    expectSameTable(runOk(withMask), runOk(withPredicate));
}

TEST(PlanMaskTest, MasksOnBothJoinSides)
{
    Plan withMasks = usersJoinOrders();
    withMasks.masks.emplace("users", maskOf(cmp(ComparisonOp::EQ, col("active"), lit(true)), usersTable()));
    withMasks.masks.emplace("orders", maskOf(cmp(ComparisonOp::GT, col("amount"), lit(30)), ordersTable()));

    Plan withPredicates = usersJoinOrders();
    withPredicates.predicates.emplace("users", cmp(ComparisonOp::EQ, col("active"), lit(true)));
    withPredicates.predicates.emplace("orders", cmp(ComparisonOp::GT, col("amount"), lit(30)));

    expectSameTable(runOk(withMasks), runOk(withPredicates));
}

TEST(PlanMaskTest, MaskOnOneSidePredicateOnTheOther)
{
    Plan mixed = usersJoinOrders();
    mixed.predicates.emplace("users", cmp(ComparisonOp::EQ, col("active"), lit(true)));
    mixed.masks.emplace("orders", Mask { 0, 1, 0, 1, 0, 0 });

    Table const result = runOk(mixed);
    // 102 is alice's (active); 104 is bob's (inactive).
    EXPECT_EQ(idsOf(result, "orders.id"), ints({ 102 }));
}

TEST(PlanMaskTest, AllZeroMaskGivesAnEmptyResult)
{
    Plan plan = usersJoinOrders();
    plan.masks.emplace("orders", Mask(kOrdersRows, 0));
    EXPECT_EQ(runOk(plan).rowCount(), 0u);
}

TEST(PlanMaskTest, AnyNonZeroByteKeepsTheRow)
{
    // As in FilterOperator's mask mode: non-zero passes.
    Plan plan = planOver(ordersTable());
    plan.masks.emplace("orders", Mask { 0, 7, 0, 255, 0, 0 });
    EXPECT_EQ(idsOf(runOk(plan)), ints({ 102, 104 }));
}

// ===========================================================================
// validate: each rule has its own Status.
// ===========================================================================

TEST(PlanValidateTest, ValidPlansPass)
{
    EXPECT_TRUE(validateStatus(planOver(employeesTable())).ok());
    EXPECT_TRUE(validateStatus(usersJoinOrders()).ok());

    Plan masked = usersJoinOrders();
    masked.masks.emplace("orders", Mask(kOrdersRows, 1));
    masked.predicates.emplace("users", cmp(ComparisonOp::EQ, col("active"), lit(true)));
    masked.projection = { "users.name", "orders.amount" };
    Status const status = validateStatus(masked);
    EXPECT_TRUE(status.ok()) << status.message();
}

TEST(PlanValidateTest, BatchSizeZeroIsInvalid)
{
    Plan plan = planOver(employeesTable());
    plan.batchSize = 0;
    EXPECT_EQ(validateStatus(plan).code(), StatusCode::InvalidArgument);
}

TEST(PlanValidateTest, NoTableIsInvalid)
{
    EXPECT_EQ(validateStatus(Plan { }).code(), StatusCode::InvalidArgument);
}

TEST(PlanValidateTest, TableStoredUnderAnotherNameIsInvalid)
{
    Plan plan;
    plan.tables.emplace("staff", employeesTable()); // the table calls itself "employees"
    Status const status = validateStatus(plan);
    EXPECT_EQ(status.code(), StatusCode::InvalidArgument);
    EXPECT_TRUE(contains(status.message(), "staff")) << status.message();
}

TEST(PlanValidateTest, TwoTablesWithoutAJoinIsInvalid)
{
    Plan plan = usersJoinOrders();
    plan.join.reset();
    EXPECT_EQ(validateStatus(plan).code(), StatusCode::InvalidArgument);
}

TEST(PlanValidateTest, JoinLeftTableMissingIsNotFound)
{
    Plan plan = usersJoinOrders();
    plan.join->leftTable = "customers";
    Status const status = validateStatus(plan);
    EXPECT_EQ(status.code(), StatusCode::NotFound);
    EXPECT_TRUE(contains(status.message(), "customers")) << status.message();
}

TEST(PlanValidateTest, JoinRightTableMissingIsNotFound)
{
    Plan plan = usersJoinOrders();
    plan.join->rightTable = "invoices";
    Status const status = validateStatus(plan);
    EXPECT_EQ(status.code(), StatusCode::NotFound);
    EXPECT_TRUE(contains(status.message(), "invoices")) << status.message();
}

TEST(PlanValidateTest, JoiningATableWithItselfIsInvalid)
{
    // A self-join needs aliases (u1, u2), which a Plan doesn't have yet.
    Plan plan = planOver(usersTable());
    plan.join = JoinSpec { "users", "id", "users", "id" };
    EXPECT_EQ(validateStatus(plan).code(), StatusCode::InvalidArgument);
}

TEST(PlanValidateTest, TableTheJoinDoesNotUseIsInvalid)
{
    Plan plan = usersJoinOrders();
    plan.tables.emplace("employees", employeesTable());
    Status const status = validateStatus(plan);
    EXPECT_EQ(status.code(), StatusCode::InvalidArgument);
    EXPECT_TRUE(contains(status.message(), "employees")) << status.message();
}

TEST(PlanValidateTest, JoinLeftColumnMissingIsNotFound)
{
    Plan plan = usersJoinOrders();
    plan.join->leftColumn = "user_id";
    Status const status = validateStatus(plan);
    EXPECT_EQ(status.code(), StatusCode::NotFound);
    EXPECT_TRUE(contains(status.message(), "user_id")) << status.message();
}

TEST(PlanValidateTest, JoinRightColumnMissingIsNotFound)
{
    Plan plan = usersJoinOrders();
    plan.join->rightColumn = "customer_id";
    Status const status = validateStatus(plan);
    EXPECT_EQ(status.code(), StatusCode::NotFound);
    EXPECT_TRUE(contains(status.message(), "customer_id")) << status.message();
}

TEST(PlanValidateTest, JoinKeysOfDifferentTypesMismatch)
{
    Plan plan = usersJoinOrders();
    plan.join->leftColumn = "name"; // String vs Integer
    EXPECT_EQ(validateStatus(plan).code(), StatusCode::TypeMismatch);
}

TEST(PlanValidateTest, FloatJoinKeysMismatchEvenOnBothSides)
{
    Plan plan;
    plan.tables.emplace("employees", employeesTable());
    plan.tables.emplace("orders", ordersTable());
    plan.join = JoinSpec { "employees", "salary", "orders", "amount" }; // Float = Float
    EXPECT_EQ(validateStatus(plan).code(), StatusCode::TypeMismatch);
}

TEST(PlanValidateTest, MaskForAnUnknownTableIsNotFound)
{
    Plan plan = planOver(employeesTable());
    plan.masks.emplace("orders", Mask(kOrdersRows, 1));
    Status const status = validateStatus(plan);
    EXPECT_EQ(status.code(), StatusCode::NotFound);
    EXPECT_TRUE(contains(status.message(), "orders")) << status.message();
}

TEST(PlanValidateTest, MaskShorterThanTheTableIsInvalid)
{
    Plan plan = planOver(employeesTable());
    plan.masks.emplace("employees", Mask(kEmployeesRows - 1, 1));
    EXPECT_EQ(validateStatus(plan).code(), StatusCode::InvalidArgument);
}

TEST(PlanValidateTest, MaskLongerThanTheTableIsInvalid)
{
    // FilterOperator would quietly ignore the extra flags; a plan whose mask
    // doesn't fit its table is a mistake in whoever built it.
    Plan plan = planOver(employeesTable());
    plan.masks.emplace("employees", Mask(kEmployeesRows + 1, 1));
    EXPECT_EQ(validateStatus(plan).code(), StatusCode::InvalidArgument);
}

TEST(PlanValidateTest, PredicateForAnUnknownTableIsNotFound)
{
    Plan plan = planOver(employeesTable());
    plan.predicates.emplace("users", cmp(ComparisonOp::EQ, col("active"), lit(true)));
    Status const status = validateStatus(plan);
    EXPECT_EQ(status.code(), StatusCode::NotFound);
    EXPECT_TRUE(contains(status.message(), "users")) << status.message();
}

TEST(PlanValidateTest, MaskAndPredicateOnOneTableIsInvalid)
{
    Plan plan = planOver(employeesTable());
    plan.masks.emplace("employees", Mask(kEmployeesRows, 1));
    plan.predicates.emplace("employees", cmp(ComparisonOp::GT, col("age"), lit(30)));
    Status const status = validateStatus(plan);
    EXPECT_EQ(status.code(), StatusCode::InvalidArgument);
    EXPECT_TRUE(contains(status.message(), "employees")) << status.message();
}

TEST(PlanValidateTest, PredicateWithAnUnknownColumnIsNotFound)
{
    Plan plan = planOver(employeesTable());
    plan.predicates.emplace("employees", cmp(ComparisonOp::GT, col("height"), lit(180)));
    Status const status = validateStatus(plan);
    EXPECT_EQ(status.code(), StatusCode::NotFound);
    EXPECT_TRUE(contains(status.message(), "height")) << status.message();
}

TEST(PlanValidateTest, PredicateTypeErrorMismatches)
{
    Plan plan = planOver(employeesTable());
    plan.predicates.emplace("employees", cmp(ComparisonOp::EQ, col("age"), lit("hunter2")));
    Status const status = validateStatus(plan);
    EXPECT_EQ(status.code(), StatusCode::TypeMismatch);
    EXPECT_FALSE(contains(status.message(), "hunter2")) << "a literal is a value; messages never hold values";
}

TEST(PlanValidateTest, PredicateTypeErrorIsFoundOnAnEmptyTable)
{
    // validate checks the query, not the data: no row is needed to find it.
    Table empty { "employees", employeesTable().schema() };
    Plan plan = planOver(std::move(empty));
    plan.predicates.emplace("employees", cmp(ComparisonOp::EQ, col("age"), lit("thirty")));
    EXPECT_EQ(validateStatus(plan).code(), StatusCode::TypeMismatch);
}

TEST(PlanValidateTest, BareColumnAsAPredicateIsInvalid)
{
    Plan plan = planOver(usersTable());
    plan.predicates.emplace("users", col("active"));
    EXPECT_EQ(validateStatus(plan).code(), StatusCode::InvalidArgument);
}

TEST(PlanValidateTest, PredicateOnTheOtherTablesColumnIsNotFound)
{
    // A table's predicate sees only that table: orders.amount isn't in users.
    Plan plan = usersJoinOrders();
    plan.predicates.emplace("users", cmp(ComparisonOp::GT, col("amount"), lit(30)));
    EXPECT_EQ(validateStatus(plan).code(), StatusCode::NotFound);
}

TEST(PlanValidateTest, ProjectedColumnMissingIsNotFound)
{
    Plan plan = planOver(employeesTable());
    plan.projection = { "id", "email" };
    Status const status = validateStatus(plan);
    EXPECT_EQ(status.code(), StatusCode::NotFound);
    EXPECT_TRUE(contains(status.message(), "email")) << status.message();
}

TEST(PlanValidateTest, UnqualifiedProjectionWithAJoinIsInvalid)
{
    // Both tables have an "id": after a join only qualified names are clear.
    Plan plan = usersJoinOrders();
    plan.projection = { "users.name", "id" };
    Status const status = validateStatus(plan);
    EXPECT_EQ(status.code(), StatusCode::InvalidArgument);
    EXPECT_TRUE(contains(status.message(), "id")) << status.message();
}

TEST(PlanValidateTest, ProjectionQualifiedWithAnotherTableIsNotFound)
{
    Plan plan = usersJoinOrders();
    plan.projection = { "products.id" };
    Status const status = validateStatus(plan);
    EXPECT_EQ(status.code(), StatusCode::NotFound);
    EXPECT_TRUE(contains(status.message(), "products")) << status.message();
}

TEST(PlanValidateTest, QualifiedProjectionOfAMissingColumnIsNotFound)
{
    Plan plan = usersJoinOrders();
    plan.projection = { "users.email" };
    Status const status = validateStatus(plan);
    EXPECT_EQ(status.code(), StatusCode::NotFound);
    EXPECT_TRUE(contains(status.message(), "email")) << status.message();
}

TEST(PlanValidateTest, ProjectionMixingStarAndNamesIsInvalid)
{
    Plan plan = planOver(employeesTable());
    plan.projection = { "*", "id" };
    EXPECT_EQ(validateStatus(plan).code(), StatusCode::InvalidArgument);
}

TEST(PlanValidateTest, SameProjectedColumnTwiceAlreadyExists)
{
    Plan plan = planOver(employeesTable());
    plan.projection = { "age", "age" };
    EXPECT_EQ(validateStatus(plan).code(), StatusCode::AlreadyExists);
}

TEST(PlanValidateTest, PlainAndQualifiedNameOfOneColumnAlreadyExists)
{
    // Without a join, "age" and "employees.age" are the same column.
    Plan plan = planOver(employeesTable());
    plan.projection = { "age", "employees.age" };
    EXPECT_EQ(validateStatus(plan).code(), StatusCode::AlreadyExists);
}

TEST(PlanValidateTest, ProjectionQualifiedWithAnotherTableWithoutAJoinIsNotFound)
{
    Plan plan = planOver(employeesTable());
    plan.projection = { "orders.id" };
    EXPECT_EQ(validateStatus(plan).code(), StatusCode::NotFound);
}

TEST(PlanValidateTest, QualifiedProjectionWithoutAJoinIsAccepted)
{
    // The query may say employees.age even with one table; the output column
    // is still called "age", as the table's own column is.
    Plan plan = planOver(employeesTable());
    plan.projection = { "employees.age", "id" };
    ASSERT_TRUE(validateStatus(plan).ok()) << validateStatus(plan).message();
    EXPECT_EQ(columnNames(runOk(plan)), (std::vector<std::string> { "age", "id" }));
}

TEST(PlanValidateTest, ProjectedNameWithATrailingDotIsNotFound)
{
    // "age." is not "age": validate must not accept a name that the
    // projection can't find afterwards.
    Plan plan = planOver(employeesTable());
    plan.projection = { "age." };
    EXPECT_EQ(validateStatus(plan).code(), StatusCode::NotFound);

    plan.projection = { "employees.age." };
    EXPECT_EQ(validateStatus(plan).code(), StatusCode::NotFound);

    Plan join = usersJoinOrders();
    join.projection = { "users.name." };
    EXPECT_EQ(validateStatus(join).code(), StatusCode::NotFound);
}

TEST(PlanValidateTest, ExecuteReturnsTheValidatorsError)
{
    Plan plan = planOver(employeesTable());
    plan.masks.emplace("employees", Mask(3, 1));
    Status const expected = validateStatus(plan);
    ASSERT_FALSE(expected.ok());

    Result<Table> result = execute(plan);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), expected.code());
    EXPECT_EQ(result.status().message(), expected.message());
}

// ===========================================================================
// buildOperatorTree
// ===========================================================================

TEST(PlanBuilderTest, RootIsAProjection)
{
    Plan const plan = usersJoinOrders();
    Result<std::unique_ptr<Operator>> tree = buildOperatorTree(plan);
    ASSERT_TRUE(tree.ok()) << tree.status().message();
    ASSERT_NE(tree.value(), nullptr);
    EXPECT_NE(dynamic_cast<ProjectionOperator*>(tree.value().get()), nullptr);
}

TEST(PlanBuilderTest, TreeRunsLikeExecute)
{
    Plan plan = usersJoinOrders();
    plan.masks.emplace("orders", Mask { 1, 1, 0, 1, 0, 1 });
    Result<std::unique_ptr<Operator>> tree = buildOperatorTree(plan);
    ASSERT_TRUE(tree.ok()) << tree.status().message();

    expectSameTable(runTreeOk(*tree.value()), runOk(plan));
}

TEST(PlanBuilderTest, LeftIsTheBuildSideEvenWhenItIsLarger)
{
    // orders (6 rows) JOIN users (4 rows). Building from the smaller table
    // would put users' columns first and change the row order.
    Plan plan;
    plan.tables.emplace("users", usersTable());
    plan.tables.emplace("orders", ordersTable());
    plan.join = JoinSpec { "orders", "user_id", "users", "id" };

    Table const result = runOk(plan);
    EXPECT_EQ(columnNames(result),
        (std::vector<std::string> { "orders.id", "orders.user_id", "orders.amount",
            "users.id", "users.name", "users.active" }));
    // In the order of the probe side: alice, bob, carol.
    EXPECT_EQ(idsOf(result, "orders.id"), ints({ 101, 102, 104, 103, 105 }));
}

TEST(PlanBuilderTest, InvalidPlanBuildsNothing)
{
    Plan plan = usersJoinOrders();
    plan.join->rightColumn = "nope";
    Result<std::unique_ptr<Operator>> tree = buildOperatorTree(plan);
    ASSERT_FALSE(tree.ok());
    EXPECT_EQ(tree.status().code(), StatusCode::NotFound);
}

TEST(PlanBuilderTest, TreeCanBeBuiltTwiceFromOnePlan)
{
    Plan plan = planOver(employeesTable());
    plan.predicates.emplace("employees", cmp(ComparisonOp::EQ, col("dept"), lit("Sales")));
    Result<std::unique_ptr<Operator>> first = buildOperatorTree(plan);
    Result<std::unique_ptr<Operator>> second = buildOperatorTree(plan);
    ASSERT_TRUE(first.ok());
    ASSERT_TRUE(second.ok());
    expectSameTable(runTreeOk(*second.value()), runTreeOk(*first.value()));
}

// ===========================================================================
// executeStreaming
// ===========================================================================

TEST(PlanStreamingTest, SameRowsAsExecute)
{
    std::vector<Plan> plans;
    plans.push_back(planOver(employeesTable()));
    plans.push_back(usersJoinOrders());
    {
        Plan plan = usersJoinOrders();
        plan.masks.emplace("orders", Mask { 0, 1, 0, 1, 0, 0 });
        plan.projection = { "users.name", "orders.amount" };
        plans.push_back(std::move(plan));
    }
    {
        Plan plan = planOver(reportEmployeesTable());
        plan.predicates.emplace("employees",
            andExpr(cmp(ComparisonOp::GTE, col("age"), lit(30)), cmp(ComparisonOp::LTE, col("age"), lit(40))));
        plan.batchSize = 3;
        plans.push_back(std::move(plan));
    }

    for (std::size_t i = 0; i < plans.size(); ++i) {
        SCOPED_TRACE("plan " + std::to_string(i));
        Table const whole = runOk(plans[i]);

        Collected streamed;
        Status const status = executeStreaming(plans[i], collectInto(streamed));
        ASSERT_TRUE(status.ok()) << status.message();
        EXPECT_EQ(streamed.rows, rowsOf(whole));
        for (auto const& schema : streamed.schemas) {
            EXPECT_EQ(schema, columnNames(whole)) << "every batch has the result's columns";
        }
    }
}

TEST(PlanStreamingTest, SinkIsCalledOncePerOutputBatch)
{
    // Batches of 3 over employees: ids 1-3, 4-6, 7-9, 10. Engineering is
    // 1, 3, 5, 10, so three batches pass something: sizes 2, 1, 1.
    Plan plan = planOver(employeesTable());
    plan.predicates.emplace("employees", cmp(ComparisonOp::EQ, col("dept"), lit("Engineering")));
    plan.batchSize = 3;

    Collected streamed;
    Status const status = executeStreaming(plan, collectInto(streamed));
    ASSERT_TRUE(status.ok()) << status.message();
    EXPECT_EQ(streamed.batchSizes, (std::vector<std::size_t> { 2, 1, 1 }));
}

TEST(PlanStreamingTest, NoRowsMeansTheSinkIsNeverCalled)
{
    Plan plan = usersJoinOrders();
    plan.masks.emplace("orders", Mask(kOrdersRows, 0));

    Collected streamed;
    Status const status = executeStreaming(plan, collectInto(streamed));
    EXPECT_TRUE(status.ok()) << status.message();
    EXPECT_TRUE(streamed.batchSizes.empty());
}

TEST(PlanStreamingTest, InvalidPlanNeverCallsTheSink)
{
    Plan plan = usersJoinOrders();
    plan.projection = { "id" };

    Collected streamed;
    Status const status = executeStreaming(plan, collectInto(streamed));
    EXPECT_EQ(status.code(), StatusCode::InvalidArgument);
    EXPECT_TRUE(streamed.batchSizes.empty());
}

TEST(PlanStreamingTest, SinkErrorStopsTheRunAndIsReturned)
{
    // A host whose client went away tells the engine to stop.
    Plan plan = planOver(employeesTable());
    plan.batchSize = 2;
    int calls = 0;
    Status const status = executeStreaming(plan, [&calls](Table const&) -> Status {
        ++calls;
        return Status::resourceExhausted("client stopped reading");
    });

    EXPECT_EQ(status.code(), StatusCode::ResourceExhausted);
    EXPECT_EQ(status.message(), "client stopped reading");
    EXPECT_EQ(calls, 1) << "no batch after the sink said stop";
}

TEST(PlanStreamingTest, EmptySinkIsInvalid)
{
    Status const status = executeStreaming(planOver(employeesTable()), BatchSink { });
    EXPECT_EQ(status.code(), StatusCode::InvalidArgument);
}

TEST(PlanStreamingTest, SamePlanStreamsTwice)
{
    Plan plan = usersJoinOrders();
    plan.predicates.emplace("users", cmp(ComparisonOp::EQ, col("active"), lit(true)));

    Collected first;
    Collected second;
    ASSERT_TRUE(executeStreaming(plan, collectInto(first)).ok());
    ASSERT_TRUE(executeStreaming(plan, collectInto(second)).ok());
    EXPECT_EQ(second.rows, first.rows);
    EXPECT_EQ(first.rows.size(), 4u);
}
