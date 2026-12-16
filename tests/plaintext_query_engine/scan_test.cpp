// Tests for ScanOperator (step 6): reads a Table in fixed-size batches.

#include "fixtures.h"
#include "operator_helpers.h"

#include <hegadb/plaintext_query_engine/Batch.h>
#include <hegadb/plaintext_query_engine/DataType.h>
#include <hegadb/plaintext_query_engine/Result.h>
#include <hegadb/plaintext_query_engine/ScanOperator.h>
#include <hegadb/plaintext_query_engine/Status.h>
#include <hegadb/plaintext_query_engine/Table.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <limits>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

using hegadb::plaintext::Batch;
using hegadb::plaintext::DataType;
using hegadb::plaintext::Result;
using hegadb::plaintext::ScanOperator;
using hegadb::plaintext::StatusCode;
using hegadb::plaintext::Table;
using hegadb::plaintext::test_support::batchSizes;
using hegadb::plaintext::test_support::columnValues;
using hegadb::plaintext::test_support::drain;
using hegadb::plaintext::test_support::ints;
using hegadb::plaintext::test_support::sourceRowsOf;
namespace fixtures = hegadb::plaintext::fixtures;

namespace {

static_assert(std::is_constructible_v<ScanOperator, Table const&, std::size_t>,
    "ScanOperator must be built from (Table const&, batch size)");

// The scan keeps a reference to the table. A temporary table would be gone
// after the constructor's full expression, leaving that reference dangling,
// so building a scan from one must not compile.
static_assert(!std::is_constructible_v<ScanOperator, Table&&, std::size_t>,
    "ScanOperator(Table&&, std::size_t) must be deleted: the scan would outlive the temporary table");

using Sizes = std::vector<std::size_t>;

} // namespace

TEST(ScanTest, BatchSize4Over10RowsYields4_4_2)
{
    Table const employees = fixtures::employeesTable();
    ScanOperator scan { employees, 4 };

    std::vector<Batch> const batches = drain(scan);

    EXPECT_EQ(batchSizes(batches), (Sizes { 4, 4, 2 }));
}

TEST(ScanTest, OtherBatchSizes)
{
    Table const employees = fixtures::employeesTable();

    for (auto const& [size, expected] : std::vector<std::pair<std::size_t, Sizes>> {
             { 1, Sizes(10, 1) },
             { 3, { 3, 3, 3, 1 } },
             { 5, { 5, 5 } },
             { 10, { 10 } },
             { 100, { 10 } },
         }) {
        ScanOperator scan { employees, size };
        EXPECT_EQ(batchSizes(drain(scan)), expected) << "batch size " << size;
    }
}

TEST(ScanTest, HugeBatchSizeGivesOneBatch)
{
    // "Everything in one batch". The scan must size its buffers by the rows
    // it actually returns, not by batchSize: reserving SIZE_MAX throws.
    Table const employees = fixtures::employeesTable();
    ScanOperator scan { employees, std::numeric_limits<std::size_t>::max() };

    EXPECT_EQ(batchSizes(drain(scan)), Sizes { 10 });
}

TEST(ScanTest, BatchesHoldTheRowsInOrderWithTheirSourceRows)
{
    Table const employees = fixtures::employeesTable();
    ScanOperator scan { employees, 4 };

    std::vector<Batch> const batches = drain(scan);

    EXPECT_EQ(columnValues(batches, "id"), ints({ 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 }));
    EXPECT_EQ(sourceRowsOf(batches), (Sizes { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9 }));
    ASSERT_EQ(batches.size(), 3u);
    EXPECT_EQ(batches[2].sourceRows, (Sizes { 8, 9 }));
}

TEST(ScanTest, BatchesKeepTheTableNameAndSchema)
{
    // The name lets a qualified column (employees.age) resolve in a batch.
    Table const employees = fixtures::employeesTable();
    ScanOperator scan { employees, 4 };

    for (Batch const& batch : drain(scan)) {
        EXPECT_EQ(batch.rows.name(), "employees");
        ASSERT_EQ(batch.rows.schema().size(), 4u);
        EXPECT_EQ(batch.rows.schema().column(2).name, "salary");
        EXPECT_EQ(batch.rows.schema().column(2).type, DataType::Float);
    }
}

TEST(ScanTest, OutputSchemaIsTheTableSchema)
{
    Table const users = fixtures::usersTable();
    ScanOperator scan { users, 2 };
    ASSERT_TRUE(scan.open().ok());

    ASSERT_EQ(scan.outputSchema().size(), 3u);
    EXPECT_EQ(scan.outputSchema().column(1).name, "name");
    scan.close();
}

TEST(ScanTest, EmptyTableReturnsNoBatchAtAll)
{
    // The end of data is an empty optional, never a batch with zero rows.
    Table const empty { "empty", fixtures::makeSchema({ { "id", DataType::Integer } }) };
    ScanOperator scan { empty, 4 };
    ASSERT_TRUE(scan.open().ok());

    Result<std::optional<Batch>> const first = scan.next();

    ASSERT_TRUE(first.ok()) << first.status().message();
    EXPECT_FALSE(first.value().has_value());
    scan.close();
}

TEST(ScanTest, NextKeepsReturningEndAfterTheEnd)
{
    Table const users = fixtures::usersTable();
    ScanOperator scan { users, 4 };
    ASSERT_TRUE(scan.open().ok());

    ASSERT_TRUE(scan.next().value().has_value()); // all 4 rows
    for (int i = 0; i < 3; ++i) {
        Result<std::optional<Batch>> const after = scan.next();
        ASSERT_TRUE(after.ok());
        EXPECT_FALSE(after.value().has_value()) << "call " << i << " after the end";
    }
    scan.close();
}

TEST(ScanTest, OpenAgainAfterCloseStartsOver)
{
    Table const employees = fixtures::employeesTable();
    ScanOperator scan { employees, 4 };

    std::vector<Batch> const first = drain(scan);
    std::vector<Batch> const second = drain(scan);

    EXPECT_EQ(batchSizes(second), (Sizes { 4, 4, 2 }));
    EXPECT_EQ(sourceRowsOf(second), sourceRowsOf(first));
}

TEST(ScanTest, BatchSizeZeroIsInvalid)
{
    Table const employees = fixtures::employeesTable();
    ScanOperator scan { employees, 0 };

    EXPECT_EQ(scan.open().code(), StatusCode::InvalidArgument);
    scan.close();
}

TEST(ScanTest, BatchesAreCopiesNotViews)
{
    // A batch owns its rows: changing the source table afterwards doesn't
    // change a batch already returned.
    Table users = fixtures::usersTable();
    ScanOperator scan { users, 10 };
    ASSERT_TRUE(scan.open().ok());
    Result<std::optional<Batch>> result = scan.next();
    ASSERT_TRUE(result.ok() && result.value().has_value());

    ASSERT_TRUE(users.appendRow({ 5, "erin", false }).ok());

    EXPECT_EQ(result.value()->rows.rowCount(), 4u);
    scan.close();
}
