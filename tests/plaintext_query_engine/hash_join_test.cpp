// Tests for HashJoinOperator (step 7): an inner equi-join. open() drains the
// build input into a hash table keyed by the build key; next() probes it with
// one batch of the probe input at a time and returns every matching pair.

#include "fixtures.h"
#include "operator_helpers.h"

#include <hegadb/plaintext_query_engine/Batch.h>
#include <hegadb/plaintext_query_engine/DataType.h>
#include <hegadb/plaintext_query_engine/Execute.h>
#include <hegadb/plaintext_query_engine/Expr.h>
#include <hegadb/plaintext_query_engine/FilterOperator.h>
#include <hegadb/plaintext_query_engine/HashJoinOperator.h>
#include <hegadb/plaintext_query_engine/Operator.h>
#include <hegadb/plaintext_query_engine/ProjectionOperator.h>
#include <hegadb/plaintext_query_engine/Result.h>
#include <hegadb/plaintext_query_engine/ScanOperator.h>
#include <hegadb/plaintext_query_engine/Schema.h>
#include <hegadb/plaintext_query_engine/Status.h>
#include <hegadb/plaintext_query_engine/Table.h>
#include <hegadb/plaintext_query_engine/Value.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

using hegadb::plaintext::Batch;
using hegadb::plaintext::cmp;
using hegadb::plaintext::col;
using hegadb::plaintext::ComparisonOp;
using hegadb::plaintext::DataType;
using hegadb::plaintext::execute;
using hegadb::plaintext::FilterOperator;
using hegadb::plaintext::HashJoinOperator;
using hegadb::plaintext::JoinInput;
using hegadb::plaintext::lit;
using hegadb::plaintext::Operator;
using hegadb::plaintext::ProjectionOperator;
using hegadb::plaintext::Result;
using hegadb::plaintext::Row;
using hegadb::plaintext::ScanOperator;
using hegadb::plaintext::Schema;
using hegadb::plaintext::Status;
using hegadb::plaintext::StatusCode;
using hegadb::plaintext::Table;
using hegadb::plaintext::Value;
using hegadb::plaintext::fixtures::appendRows;
using hegadb::plaintext::fixtures::makeSchema;
using hegadb::plaintext::test_support::batchSizes;
using hegadb::plaintext::test_support::columnValues;
using hegadb::plaintext::test_support::drain;
using hegadb::plaintext::test_support::FakeOperator;
using hegadb::plaintext::test_support::ints;
using hegadb::plaintext::test_support::sourceRowsOf;
namespace fixtures = hegadb::plaintext::fixtures;

namespace {

static_assert(std::is_base_of_v<Operator, HashJoinOperator>, "a HashJoinOperator is an Operator");
static_assert(std::is_constructible_v<HashJoinOperator, JoinInput, JoinInput>,
    "HashJoinOperator(JoinInput build, JoinInput probe)");
static_assert(!std::is_copy_constructible_v<HashJoinOperator>, "a HashJoinOperator owns its children: not copyable");

using Names = std::vector<std::string>;

std::unique_ptr<Operator> scan(Table const& table, std::size_t batchSize)
{
    return std::make_unique<ScanOperator>(table, batchSize);
}

// users (build, key id) JOIN orders (probe, key user_id): the plan's example.
HashJoinOperator usersJoinOrders(Table const& users, Table const& orders, std::size_t usersBatch = 4,
    std::size_t ordersBatch = 2)
{
    return HashJoinOperator {
        JoinInput { scan(users, usersBatch), "users", "id" },
        JoinInput { scan(orders, ordersBatch), "orders", "user_id" },
    };
}

// The same, on the heap, to be the child of another operator.
std::unique_ptr<Operator> usersJoinOrdersChild(Table const& users, Table const& orders)
{
    return std::make_unique<HashJoinOperator>(
        JoinInput { scan(users, 4), "users", "id" },
        JoinInput { scan(orders, 2), "orders", "user_id" });
}

// The code of open(), after which the join is closed again.
StatusCode openCode(HashJoinOperator& join)
{
    Status const status = join.open();
    join.close();
    return status.code();
}

// Every row of every batch, in order.
std::vector<Row> rowsOf(std::vector<Batch> const& batches)
{
    std::vector<Row> rows;
    for (Batch const& batch : batches) {
        for (std::size_t i = 0; i < batch.rows.rowCount(); ++i) {
            rows.push_back(batch.rows.row(i));
        }
    }
    return rows;
}

std::vector<Row> rowsOf(Table const& table)
{
    std::vector<Row> rows;
    for (std::size_t i = 0; i < table.rowCount(); ++i) {
        rows.push_back(table.row(i));
    }
    return rows;
}

Names namesOf(Schema const& schema)
{
    Names names;
    for (std::size_t i = 0; i < schema.size(); ++i) {
        names.push_back(schema.column(i).name);
    }
    return names;
}

std::vector<Value> strings(std::vector<std::string> const& texts)
{
    return { texts.begin(), texts.end() };
}

// A batch of `table`'s rows at the given indexes, as Scan would make it.
Batch batchOf(Table const& table, std::vector<std::size_t> const& indexes)
{
    Table rows { table.name(), table.schema() };
    for (std::size_t i : indexes) {
        EXPECT_TRUE(rows.appendRow(table.row(i)).ok());
    }
    return Batch { std::move(rows), indexes };
}

// Two small tables with repeated keys:
//   left  (k, a): (1, a1) (1, a2) (2, a3)
//   right (k, b): (1, b1) (3, b2) (1, b3) (1, b4)
// Key 1 appears twice on the left and three times on the right: 2 x 3 = 6
// pairs. Key 2 and key 3 have no partner.
Table leftTable()
{
    Table table { "left", makeSchema({ { "k", DataType::Integer }, { "a", DataType::String } }) };
    appendRows(table, { { 1, "a1" }, { 1, "a2" }, { 2, "a3" } });
    return table;
}

Table rightTable()
{
    Table table { "right", makeSchema({ { "k", DataType::Integer }, { "b", DataType::String } }) };
    appendRows(table, { { 1, "b1" }, { 3, "b2" }, { 1, "b3" }, { 1, "b4" } });
    return table;
}

} // namespace

// ---------------------------------------------------------------------------
// The plan's example: users JOIN orders ON users.id = orders.user_id
// ---------------------------------------------------------------------------

TEST(HashJoinTest, UsersJoinOrdersGivesFiveRows)
{
    // Order 106 points at user 9 (no such user) and dave has no orders, so
    // 5 of the 6 orders find their user.
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    HashJoinOperator join = usersJoinOrders(users, orders);

    std::vector<Row> const expected {
        { 1, "alice", true, 101, 1, 25.5 },
        { 1, "alice", true, 102, 1, 100.0 },
        { 3, "carol", true, 103, 3, 7.25 },
        { 2, "bob", false, 104, 2, 60.0 },
        { 3, "carol", true, 105, 3, 42.0 },
    };
    EXPECT_EQ(rowsOf(drain(join)), expected);
}

TEST(HashJoinTest, OutputSchemaIsQualifiedBuildColumnsThenProbeColumns)
{
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    HashJoinOperator join = usersJoinOrders(users, orders);
    ASSERT_TRUE(join.open().ok());

    Schema const& schema = join.outputSchema();

    EXPECT_EQ(namesOf(schema),
        (Names { "users.id", "users.name", "users.active", "orders.id", "orders.user_id", "orders.amount" }));
    ASSERT_EQ(schema.size(), 6u);
    EXPECT_EQ(schema.column(0).type, DataType::Integer);
    EXPECT_EQ(schema.column(1).type, DataType::String);
    EXPECT_EQ(schema.column(2).type, DataType::Boolean);
    EXPECT_EQ(schema.column(5).type, DataType::Float);
    join.close();
}

TEST(HashJoinTest, RowsComeInProbeOrderThenBuildOrder)
{
    // Swap the sides: build orders (key user_id), probe users (key id). For
    // each user in turn, its orders come in the order they were built.
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    HashJoinOperator join {
        JoinInput { scan(orders, 4), "orders", "user_id" },
        JoinInput { scan(users, 4), "users", "id" },
    };

    std::vector<Batch> const batches = drain(join);

    EXPECT_EQ(columnValues(batches, "orders.id"), ints({ 101, 102, 104, 103, 105 }));
    EXPECT_EQ(columnValues(batches, "users.name"), strings({ "alice", "alice", "bob", "carol", "carol" }));
    EXPECT_EQ(namesOf(join.outputSchema()).front(), "orders.id");
}

TEST(HashJoinTest, OneOutputBatchPerProbeBatchThatHasAMatch)
{
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();

    // orders in batches of 2: {101,102} {103,104} {105,106}. 106 has no user.
    HashJoinOperator byTwo = usersJoinOrders(users, orders, 4, 2);
    EXPECT_EQ(batchSizes(drain(byTwo)), (std::vector<std::size_t> { 2, 2, 1 }));

    // One order per batch: the batch holding 106 alone matches nothing and is
    // skipped, never returned empty.
    HashJoinOperator byOne = usersJoinOrders(users, orders, 4, 1);
    EXPECT_EQ(batchSizes(drain(byOne)), (std::vector<std::size_t> { 1, 1, 1, 1, 1 }));
}

TEST(HashJoinTest, ABatchCanHoldMoreRowsThanTheProbeBatch)
{
    // One user per probe batch, but alice has 2 orders: her batch has 2 rows.
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    HashJoinOperator join {
        JoinInput { scan(orders, 6), "orders", "user_id" },
        JoinInput { scan(users, 1), "users", "id" },
    };

    EXPECT_EQ(batchSizes(drain(join)), (std::vector<std::size_t> { 2, 1, 2 }));
}

TEST(HashJoinTest, SourceRowsNumberTheJoinOutputFromZero)
{
    // A joined row has no single source row, so the join's output is a new
    // relation: its rows are numbered 0, 1, 2, ... across all batches. Here
    // the probe side's own source rows would be 0, 0, 1, 2, 2 (alice twice,
    // bob, carol twice).
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    HashJoinOperator join {
        JoinInput { scan(orders, 4), "orders", "user_id" },
        JoinInput { scan(users, 2), "users", "id" },
    };

    EXPECT_EQ(sourceRowsOf(drain(join)), (std::vector<std::size_t> { 0, 1, 2, 3, 4 }));
}

TEST(HashJoinTest, BatchesAreNamedJoin)
{
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    HashJoinOperator join = usersJoinOrders(users, orders);

    std::vector<Batch> const batches = drain(join);

    ASSERT_FALSE(batches.empty());
    for (Batch const& batch : batches) {
        EXPECT_EQ(batch.rows.name(), "join");
    }
}

TEST(HashJoinTest, ResultDoesNotDependOnBatchSizes)
{
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    HashJoinOperator reference = usersJoinOrders(users, orders, 4, 6);
    std::vector<Row> const expected = rowsOf(drain(reference));
    ASSERT_EQ(expected.size(), 5u);

    for (std::size_t usersBatch : std::vector<std::size_t> { 1, 3, 100 }) {
        for (std::size_t ordersBatch : std::vector<std::size_t> { 1, 2, 5, 100 }) {
            HashJoinOperator join = usersJoinOrders(users, orders, usersBatch, ordersBatch);
            EXPECT_EQ(rowsOf(drain(join)), expected) << "users batch " << usersBatch << ", orders batch " << ordersBatch;
        }
    }
}

// ---------------------------------------------------------------------------
// Duplicates, no matches, empty sides, other key types
// ---------------------------------------------------------------------------

TEST(HashJoinTest, DuplicateKeysOnBothSidesGiveEveryPair)
{
    Table const left = leftTable();
    Table const right = rightTable();
    HashJoinOperator join {
        JoinInput { scan(left, 2), "l", "k" },
        JoinInput { scan(right, 2), "r", "k" },
    };

    std::vector<Batch> const batches = drain(join);

    // For each right row with key 1 (b1, b3, b4), both left rows (a1, a2).
    EXPECT_EQ(columnValues(batches, "r.b"), strings({ "b1", "b1", "b3", "b3", "b4", "b4" }));
    EXPECT_EQ(columnValues(batches, "l.a"), strings({ "a1", "a2", "a1", "a2", "a1", "a2" }));
}

TEST(HashJoinTest, NoMatchingKeyGivesNoBatchAtAll)
{
    Table const left = leftTable();
    Table right { "right", makeSchema({ { "k", DataType::Integer }, { "b", DataType::String } }) };
    appendRows(right, { { 7, "b1" }, { 8, "b2" } });
    HashJoinOperator join {
        JoinInput { scan(left, 2), "l", "k" },
        JoinInput { scan(right, 2), "r", "k" },
    };

    EXPECT_TRUE(drain(join).empty());
}

TEST(HashJoinTest, EmptyBuildSideGivesAnEmptyResultWithTheSchema)
{
    Table const noUsers { "users", fixtures::usersTable().schema() };
    Table const orders = fixtures::ordersTable();
    HashJoinOperator join = usersJoinOrders(noUsers, orders);

    Result<Table> const result = execute(join);

    ASSERT_TRUE(result.ok()) << result.status().message();
    EXPECT_EQ(result.value().rowCount(), 0u);
    EXPECT_EQ(result.value().schema().size(), 6u);
}

TEST(HashJoinTest, EmptyProbeSideGivesAnEmptyResultWithTheSchema)
{
    Table const users = fixtures::usersTable();
    Table const noOrders { "orders", fixtures::ordersTable().schema() };
    HashJoinOperator join = usersJoinOrders(users, noOrders);

    Result<Table> const result = execute(join);

    ASSERT_TRUE(result.ok()) << result.status().message();
    EXPECT_EQ(result.value().rowCount(), 0u);
    EXPECT_EQ(namesOf(result.value().schema()).back(), "orders.amount");
}

TEST(HashJoinTest, BooleanKeysJoin)
{
    // A self-join needs two qualifiers, like SQL aliases: u1 and u2.
    // active: alice, carol, dave true (3 x 3 = 9 pairs), bob false (1 pair).
    Table const users = fixtures::usersTable();
    HashJoinOperator join {
        JoinInput { scan(users, 4), "u1", "active" },
        JoinInput { scan(users, 4), "u2", "active" },
    };

    std::vector<Batch> const batches = drain(join);

    EXPECT_EQ(rowsOf(batches).size(), 10u);
    EXPECT_EQ(columnValues(batches, "u1.active"), columnValues(batches, "u2.active"));
}

TEST(HashJoinTest, StringKeysJoin)
{
    Table const users = fixtures::usersTable();
    HashJoinOperator join {
        JoinInput { scan(users, 4), "u1", "name" },
        JoinInput { scan(users, 3), "u2", "name" },
    };

    std::vector<Batch> const batches = drain(join);

    EXPECT_EQ(columnValues(batches, "u1.id"), ints({ 1, 2, 3, 4 }));
    EXPECT_EQ(columnValues(batches, "u2.id"), ints({ 1, 2, 3, 4 }));
}

// ---------------------------------------------------------------------------
// With the other operators
// ---------------------------------------------------------------------------

TEST(HashJoinTest, JoinAfterAFilter)
{
    // Only active users are built: bob (order 104) drops out.
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    auto activeUsers = std::make_unique<FilterOperator>(scan(users, 4), cmp(ComparisonOp::EQ, col("active"), lit(true)));
    HashJoinOperator join {
        JoinInput { std::move(activeUsers), "users", "id" },
        JoinInput { scan(orders, 2), "orders", "user_id" },
    };

    EXPECT_EQ(columnValues(drain(join), "orders.id"), ints({ 101, 102, 103, 105 }));
}

TEST(HashJoinTest, FilterAboveAJoinUsesTheQualifiedName)
{
    // Above a join, a column's name *is* "orders.amount", so it is looked up
    // as one unqualified name.
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    FilterOperator filter { usersJoinOrdersChild(users, orders), cmp(ComparisonOp::GT, col("orders.amount"), lit(50.0)) };

    std::vector<Batch> const batches = drain(filter);

    EXPECT_EQ(columnValues(batches, "orders.id"), ints({ 102, 104 }));
    EXPECT_EQ(columnValues(batches, "users.name"), strings({ "alice", "bob" }));
}

TEST(HashJoinTest, ProjectionAboveAJoin)
{
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    ProjectionOperator projection { usersJoinOrdersChild(users, orders), Names { "orders.id", "users.name" } };

    Result<Table> const result = execute(projection);

    ASSERT_TRUE(result.ok()) << result.status().message();
    EXPECT_EQ(namesOf(result.value().schema()), (Names { "orders.id", "users.name" }));
    EXPECT_EQ(columnValues(result.value(), "users.name"), strings({ "alice", "alice", "carol", "bob", "carol" }));
}

TEST(HashJoinTest, JoinAboveAProjection)
{
    // A projection's output schema exists only once it is open, so the join
    // must open its children before it reads their schemas.
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    HashJoinOperator join {
        JoinInput { std::make_unique<ProjectionOperator>(scan(users, 4), Names { "id", "name" }), "users", "id" },
        JoinInput { scan(orders, 2), "orders", "user_id" },
    };

    Result<Table> const result = execute(join);

    ASSERT_TRUE(result.ok()) << result.status().message();
    EXPECT_EQ(result.value().rowCount(), 5u);
    EXPECT_EQ(namesOf(result.value().schema()).size(), 5u); // users.id, users.name, 3 orders columns
}

TEST(HashJoinTest, ExecuteGivesTheJoinedTable)
{
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    HashJoinOperator join = usersJoinOrders(users, orders);

    Result<Table> const result = execute(join);

    ASSERT_TRUE(result.ok()) << result.status().message();
    EXPECT_EQ(result.value().name(), "result");
    EXPECT_EQ(result.value().rowCount(), 5u);
    EXPECT_EQ(columnValues(result.value(), "orders.id"), ints({ 101, 102, 103, 104, 105 }));
}

// ---------------------------------------------------------------------------
// Errors: all from open(), before any row is read
// ---------------------------------------------------------------------------

TEST(HashJoinTest, KeyTypesMustMatch)
{
    // users.name is a String, orders.user_id an Integer.
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    HashJoinOperator join {
        JoinInput { scan(users, 4), "users", "name" },
        JoinInput { scan(orders, 4), "orders", "user_id" },
    };

    EXPECT_EQ(openCode(join), StatusCode::TypeMismatch);
}

TEST(HashJoinTest, IntegerAndFloatKeysDoNotMix)
{
    // A comparison would allow Integer = Float; a join key does not.
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    HashJoinOperator join {
        JoinInput { scan(users, 4), "users", "id" },
        JoinInput { scan(orders, 4), "orders", "amount" },
    };

    EXPECT_EQ(openCode(join), StatusCode::TypeMismatch);
}

TEST(HashJoinTest, FloatKeysAreRejectedEvenWhenBothSidesAreFloat)
{
    Table const orders = fixtures::ordersTable();
    HashJoinOperator join {
        JoinInput { scan(orders, 4), "o1", "amount" },
        JoinInput { scan(orders, 4), "o2", "amount" },
    };

    EXPECT_EQ(openCode(join), StatusCode::TypeMismatch);
}

TEST(HashJoinTest, UnknownBuildKeyIsNotFound)
{
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    HashJoinOperator join {
        JoinInput { scan(users, 4), "users", "ID" },
        JoinInput { scan(orders, 4), "orders", "user_id" },
    };

    EXPECT_EQ(openCode(join), StatusCode::NotFound);
}

TEST(HashJoinTest, UnknownProbeKeyIsNotFound)
{
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    HashJoinOperator join {
        JoinInput { scan(users, 4), "users", "id" },
        JoinInput { scan(orders, 4), "orders", "userid" },
    };

    EXPECT_EQ(openCode(join), StatusCode::NotFound);
}

TEST(HashJoinTest, MissingChildIsInvalid)
{
    Table const users = fixtures::usersTable();

    HashJoinOperator noBuild {
        JoinInput { nullptr, "a", "id" },
        JoinInput { scan(users, 4), "b", "id" },
    };
    EXPECT_EQ(openCode(noBuild), StatusCode::InvalidArgument);

    HashJoinOperator noProbe {
        JoinInput { scan(users, 4), "a", "id" },
        JoinInput { nullptr, "b", "id" },
    };
    EXPECT_EQ(openCode(noProbe), StatusCode::InvalidArgument);
}

TEST(HashJoinTest, EmptyQualifierIsInvalid)
{
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    HashJoinOperator join {
        JoinInput { scan(users, 4), "", "id" },
        JoinInput { scan(orders, 4), "orders", "user_id" },
    };

    EXPECT_EQ(openCode(join), StatusCode::InvalidArgument);
}

TEST(HashJoinTest, SameQualifierOnBothSidesIsRejected)
{
    // users.id would appear twice in the output schema.
    Table const users = fixtures::usersTable();
    HashJoinOperator join {
        JoinInput { scan(users, 4), "users", "id" },
        JoinInput { scan(users, 4), "users", "id" },
    };

    EXPECT_EQ(openCode(join), StatusCode::AlreadyExists);
}

TEST(HashJoinTest, KeyErrorsComeBeforeAnyRowIsRead)
{
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    auto build = std::make_unique<FakeOperator>(users.schema(), std::vector<Batch> { batchOf(users, { 0, 1 }) });
    auto probe = std::make_unique<FakeOperator>(orders.schema(), std::vector<Batch> { batchOf(orders, { 0 }) });
    FakeOperator* buildSpy = build.get();
    FakeOperator* probeSpy = probe.get();
    HashJoinOperator join {
        JoinInput { std::move(build), "users", "name" },
        JoinInput { std::move(probe), "orders", "user_id" },
    };

    EXPECT_EQ(openCode(join), StatusCode::TypeMismatch);
    EXPECT_EQ(buildSpy->nexts, 0);
    EXPECT_EQ(probeSpy->nexts, 0);
}

TEST(HashJoinTest, NameClashIsFoundBeforeAnyRowIsRead)
{
    // Different keys, same qualifier: t.id comes from both sides. That is
    // known from the schemas alone, so no build row may be read first.
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    auto build = std::make_unique<FakeOperator>(users.schema(), std::vector<Batch> { batchOf(users, { 0, 1 }) });
    FakeOperator* buildSpy = build.get();
    HashJoinOperator join {
        JoinInput { std::move(build), "t", "id" },
        JoinInput { scan(orders, 2), "t", "user_id" },
    };

    EXPECT_EQ(openCode(join), StatusCode::AlreadyExists);
    EXPECT_EQ(buildSpy->nexts, 0);
}

// ---------------------------------------------------------------------------
// Lifecycle, with fake children
// ---------------------------------------------------------------------------

TEST(HashJoinTest, OpenDrainsTheBuildSideAndReadsNoProbeRow)
{
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    auto build = std::make_unique<FakeOperator>(users.schema(),
        std::vector<Batch> { batchOf(users, { 0 }), batchOf(users, { 1, 2 }), batchOf(users, { 3 }) });
    auto probe = std::make_unique<FakeOperator>(orders.schema(), std::vector<Batch> { batchOf(orders, { 0, 1 }) });
    FakeOperator* buildSpy = build.get();
    FakeOperator* probeSpy = probe.get();
    HashJoinOperator join {
        JoinInput { std::move(build), "users", "id" },
        JoinInput { std::move(probe), "orders", "user_id" },
    };

    ASSERT_TRUE(join.open().ok());

    EXPECT_EQ(buildSpy->nexts, 4); // 3 batches, then the end
    EXPECT_EQ(probeSpy->opens, 1);
    EXPECT_EQ(probeSpy->nexts, 0);
    join.close();
}

TEST(HashJoinTest, CloseClosesBothChildren)
{
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    auto build = std::make_unique<FakeOperator>(users.schema(), std::vector<Batch> { batchOf(users, { 0, 1, 2, 3 }) });
    auto probe = std::make_unique<FakeOperator>(orders.schema(), std::vector<Batch> { batchOf(orders, { 0, 1, 2 }) });
    FakeOperator* buildSpy = build.get();
    FakeOperator* probeSpy = probe.get();
    HashJoinOperator join {
        JoinInput { std::move(build), "users", "id" },
        JoinInput { std::move(probe), "orders", "user_id" },
    };

    EXPECT_EQ(rowsOf(drain(join)).size(), 3u); // orders 101, 102, 103

    EXPECT_EQ(buildSpy->closes, 1);
    EXPECT_EQ(probeSpy->closes, 1);
}

TEST(HashJoinTest, BuildNextErrorFailsOpenAndLeavesNoChildOpen)
{
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    auto build = std::make_unique<FakeOperator>(users.schema(), std::vector<Batch> { batchOf(users, { 0, 1 }) });
    build->failNextAt = 0;
    auto probe = std::make_unique<FakeOperator>(orders.schema(), std::vector<Batch> {});
    FakeOperator* buildSpy = build.get();
    FakeOperator* probeSpy = probe.get();
    HashJoinOperator join {
        JoinInput { std::move(build), "users", "id" },
        JoinInput { std::move(probe), "orders", "user_id" },
    };

    EXPECT_EQ(openCode(join), StatusCode::Internal);

    // Every child that was opened has been closed again.
    EXPECT_EQ(buildSpy->closes, buildSpy->opens);
    EXPECT_EQ(probeSpy->closes, probeSpy->opens);
}

TEST(HashJoinTest, ProbeOpenErrorIsReturnedAndTheBuildSideIsClosed)
{
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    auto build = std::make_unique<FakeOperator>(users.schema(), std::vector<Batch> {});
    auto probe = std::make_unique<FakeOperator>(orders.schema(), std::vector<Batch> {});
    probe->failOpen = true;
    FakeOperator* buildSpy = build.get();
    HashJoinOperator join {
        JoinInput { std::move(build), "users", "id" },
        JoinInput { std::move(probe), "orders", "user_id" },
    };

    EXPECT_EQ(openCode(join), StatusCode::Internal);
    EXPECT_EQ(buildSpy->opens, 1);
    EXPECT_EQ(buildSpy->closes, 1);
}

TEST(HashJoinTest, ProbeNextErrorIsReturnedByNext)
{
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    auto probe = std::make_unique<FakeOperator>(orders.schema(), std::vector<Batch> { batchOf(orders, { 0 }) });
    probe->failNextAt = 0;
    HashJoinOperator join {
        JoinInput { scan(users, 4), "users", "id" },
        JoinInput { std::move(probe), "orders", "user_id" },
    };
    ASSERT_TRUE(join.open().ok());

    Result<std::optional<Batch>> const result = join.next();

    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::Internal);
    join.close();
}

TEST(HashJoinTest, OpenAfterAFailedOpenGivesEachPairOnce)
{
    // A failed open() must not leave half a hash table behind for the next
    // open() to add to.
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    auto probe = std::make_unique<FakeOperator>(orders.schema(), std::vector<Batch> { batchOf(orders, { 0, 1, 2, 3, 4, 5 }) });
    probe->failOpen = true;
    FakeOperator* probeSpy = probe.get();
    HashJoinOperator join {
        JoinInput { scan(users, 4), "users", "id" },
        JoinInput { std::move(probe), "orders", "user_id" },
    };
    ASSERT_EQ(openCode(join), StatusCode::Internal);

    probeSpy->failOpen = false;

    EXPECT_EQ(rowsOf(drain(join)).size(), 5u);
}

TEST(HashJoinTest, FailedOpenUnderAnotherOperatorLeavesNothingOpen)
{
    // A parent treats a failed child open() as "nothing to close": the filter
    // returns the error without calling the join's close(), and its own
    // close() does nothing because the filter never opened. So the join must
    // clean up inside open(), or the plan can't run again.
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    auto probe = std::make_unique<FakeOperator>(orders.schema(), std::vector<Batch> { batchOf(orders, { 0, 1, 2, 3, 4, 5 }) });
    probe->failOpen = true;
    FakeOperator* probeSpy = probe.get();
    auto join = std::make_unique<HashJoinOperator>(
        JoinInput { scan(users, 4), "users", "id" },
        JoinInput { std::move(probe), "orders", "user_id" });
    FilterOperator filter { std::move(join), cmp(ComparisonOp::GT, col("orders.amount"), lit(0.0)) };
    ASSERT_FALSE(execute(filter).ok());

    probeSpy->failOpen = false;
    Result<Table> const again = execute(filter);

    ASSERT_TRUE(again.ok()) << again.status().message();
    EXPECT_EQ(again.value().rowCount(), 5u);
}

TEST(HashJoinTest, OutputSchemaStaysValidAfterClose)
{
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    HashJoinOperator join = usersJoinOrders(users, orders);

    drain(join);

    EXPECT_EQ(join.outputSchema().size(), 6u);
    EXPECT_EQ(namesOf(join.outputSchema()).front(), "users.id");
}

TEST(HashJoinTest, SamePlanCanRunTwice)
{
    // open() after close() starts over: the build side is drained again and
    // the output is numbered from 0 again.
    Table const users = fixtures::usersTable();
    Table const orders = fixtures::ordersTable();
    HashJoinOperator join = usersJoinOrders(users, orders);

    std::vector<Batch> const first = drain(join);
    std::vector<Batch> const second = drain(join);

    EXPECT_EQ(rowsOf(second), rowsOf(first));
    EXPECT_EQ(sourceRowsOf(second), sourceRowsOf(first));
    EXPECT_EQ(namesOf(join.outputSchema()).size(), 6u);
}

TEST(HashJoinTest, RowsMatchANestedLoopJoin)
{
    // The slow, obvious answer: compare every pair. Probe order outside,
    // build order inside, the same order the hash join promises.
    Table const left = leftTable();
    Table const right = rightTable();
    std::vector<Row> expected;
    for (Row const& r : rowsOf(right)) {
        for (Row const& l : rowsOf(left)) {
            if (l[0] == r[0]) {
                Row joined = l;
                joined.insert(joined.end(), r.begin(), r.end());
                expected.push_back(joined);
            }
        }
    }
    HashJoinOperator join {
        JoinInput { scan(left, 1), "l", "k" },
        JoinInput { scan(right, 3), "r", "k" },
    };

    Result<Table> const result = execute(join);

    ASSERT_TRUE(result.ok()) << result.status().message();
    EXPECT_EQ(rowsOf(result.value()), expected);
}
