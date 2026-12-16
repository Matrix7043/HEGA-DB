// Tests for ProjectionOperator (step 6): keeps the requested columns, in the
// requested order. Names are resolved against the child's schema in open().

#include "fixtures.h"
#include "operator_helpers.h"

#include <hegadb/plaintext_query_engine/Batch.h>
#include <hegadb/plaintext_query_engine/DataType.h>
#include <hegadb/plaintext_query_engine/Operator.h>
#include <hegadb/plaintext_query_engine/ProjectionOperator.h>
#include <hegadb/plaintext_query_engine/ScanOperator.h>
#include <hegadb/plaintext_query_engine/Status.h>
#include <hegadb/plaintext_query_engine/Table.h>
#include <hegadb/plaintext_query_engine/Value.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

using hegadb::plaintext::Batch;
using hegadb::plaintext::DataType;
using hegadb::plaintext::Operator;
using hegadb::plaintext::ProjectionOperator;
using hegadb::plaintext::ScanOperator;
using hegadb::plaintext::Status;
using hegadb::plaintext::StatusCode;
using hegadb::plaintext::Table;
using hegadb::plaintext::Value;
using hegadb::plaintext::test_support::columnValues;
using hegadb::plaintext::test_support::drain;
using hegadb::plaintext::test_support::FakeOperator;
using hegadb::plaintext::test_support::ints;
using hegadb::plaintext::test_support::sourceRowsOf;
namespace fixtures = hegadb::plaintext::fixtures;

namespace {

static_assert(std::is_constructible_v<ProjectionOperator, std::unique_ptr<Operator>, std::vector<std::string>>,
    "ProjectionOperator(std::unique_ptr<Operator> child, std::vector<std::string> columns)");
static_assert(!std::is_copy_constructible_v<ProjectionOperator>, "a ProjectionOperator owns its child: not copyable");

using Names = std::vector<std::string>;

std::unique_ptr<Operator> scan(Table const& table, std::size_t batchSize)
{
    return std::make_unique<ScanOperator>(table, batchSize);
}

// The code of open(), after which the projection is closed again.
StatusCode openCode(ProjectionOperator& projection)
{
    Status const status = projection.open();
    projection.close();
    return status.code();
}

} // namespace

TEST(ProjectionTest, KeepsTheRequestedColumnsInTheRequestedOrder)
{
    Table const employees = fixtures::employeesTable();
    ProjectionOperator projection { scan(employees, 4), Names { "dept", "id" } };

    std::vector<Batch> const batches = drain(projection);

    ASSERT_FALSE(batches.empty());
    for (Batch const& batch : batches) {
        ASSERT_EQ(batch.rows.schema().size(), 2u);
        EXPECT_EQ(batch.rows.schema().column(0).name, "dept");
        EXPECT_EQ(batch.rows.schema().column(0).type, DataType::String);
        EXPECT_EQ(batch.rows.schema().column(1).name, "id");
        EXPECT_EQ(batch.rows.schema().column(1).type, DataType::Integer);
    }
    EXPECT_EQ(batches[0].rows.row(0), (std::vector<Value> { std::string { "Engineering" }, std::int64_t { 1 } }));
    EXPECT_EQ(columnValues(batches, "id"), ints({ 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 }));
}

TEST(ProjectionTest, OutputSchemaIsKnownAfterOpen)
{
    Table const employees = fixtures::employeesTable();
    ProjectionOperator projection { scan(employees, 4), Names { "salary", "age" } };
    ASSERT_TRUE(projection.open().ok());

    ASSERT_EQ(projection.outputSchema().size(), 2u);
    EXPECT_EQ(projection.outputSchema().column(0).name, "salary");
    EXPECT_EQ(projection.outputSchema().column(1).name, "age");
    projection.close();
}

TEST(ProjectionTest, StarKeepsEveryColumn)
{
    Table const users = fixtures::usersTable();
    ProjectionOperator projection { scan(users, 3), Names { "*" } };

    std::vector<Batch> const batches = drain(projection);

    ASSERT_FALSE(batches.empty());
    EXPECT_EQ(batches[0].rows.schema().size(), 3u);
    EXPECT_EQ(batches[0].rows.row(0), users.row(0));
    EXPECT_EQ(projection.outputSchema().column(2).name, "active");
}

TEST(ProjectionTest, AColumnCanBeTheOnlyOne)
{
    Table const users = fixtures::usersTable();
    ProjectionOperator projection { scan(users, 3), Names { "name" } };

    std::vector<Batch> const batches = drain(projection);

    EXPECT_EQ(columnValues(batches, "name"),
        (std::vector<Value> { std::string { "alice" }, std::string { "bob" }, std::string { "carol" }, std::string { "dave" } }));
}

TEST(ProjectionTest, SourceRowsAndTableNamePassThrough)
{
    Table const employees = fixtures::employeesTable();
    ProjectionOperator projection { scan(employees, 4), Names { "age" } };

    std::vector<Batch> const batches = drain(projection);

    EXPECT_EQ(sourceRowsOf(batches), (std::vector<std::size_t> { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9 }));
    for (Batch const& batch : batches) {
        EXPECT_EQ(batch.rows.name(), "employees");
    }
}

// ---------------------------------------------------------------------------
// Errors: reported by open(), before any batch is read
// ---------------------------------------------------------------------------

TEST(ProjectionTest, UnknownColumnFailsInOpen)
{
    Table const employees = fixtures::employeesTable();
    ProjectionOperator projection { scan(employees, 4), Names { "id", "height" } };

    Status const status = projection.open();

    EXPECT_EQ(status.code(), StatusCode::NotFound);
    EXPECT_NE(status.message().find("height"), std::string::npos)
        << "message should name the missing column, got: " << status.message();
    projection.close();
}

TEST(ProjectionTest, ColumnNamesAreCaseSensitive)
{
    Table const employees = fixtures::employeesTable();
    ProjectionOperator projection { scan(employees, 4), Names { "AGE" } };

    EXPECT_EQ(openCode(projection), StatusCode::NotFound);
}

TEST(ProjectionTest, DuplicateColumnIsRejected)
{
    // SELECT age, age: the output schema can't hold two columns named "age"
    // (Schema::addColumn's rule).
    Table const employees = fixtures::employeesTable();
    ProjectionOperator projection { scan(employees, 4), Names { "age", "age" } };

    EXPECT_EQ(openCode(projection), StatusCode::AlreadyExists);
}

TEST(ProjectionTest, EmptyColumnListIsInvalid)
{
    Table const employees = fixtures::employeesTable();
    ProjectionOperator projection { scan(employees, 4), Names {} };

    EXPECT_EQ(openCode(projection), StatusCode::InvalidArgument);
}

TEST(ProjectionTest, StarMixedWithNamesIsInvalid)
{
    Table const employees = fixtures::employeesTable();
    ProjectionOperator projection { scan(employees, 4), Names { "*", "age" } };

    EXPECT_EQ(openCode(projection), StatusCode::InvalidArgument);
}

TEST(ProjectionTest, StarMixedWithNamesIsInvalidWhateverTheOtherNames)
{
    // The list's shape is wrong before any name is looked up, so an unknown
    // name next to '*' doesn't turn it into NotFound.
    Table const employees = fixtures::employeesTable();
    ProjectionOperator projection { scan(employees, 4), Names { "nope", "*" } };

    EXPECT_EQ(openCode(projection), StatusCode::InvalidArgument);
}

TEST(ProjectionTest, MissingChildIsInvalid)
{
    ProjectionOperator projection { nullptr, Names { "*" } };

    EXPECT_EQ(openCode(projection), StatusCode::InvalidArgument);
}

// ---------------------------------------------------------------------------
// Lifecycle, with a fake child
// ---------------------------------------------------------------------------

TEST(ProjectionTest, OpensTheChildBeforeResolvingAndClosesIt)
{
    Table const users = fixtures::usersTable();
    auto fake = std::make_unique<FakeOperator>(users.schema(), std::vector<Batch> {});
    FakeOperator* spy = fake.get();
    ProjectionOperator projection { std::move(fake), Names { "name" } };

    EXPECT_TRUE(drain(projection).empty());
    EXPECT_EQ(spy->opens, 1);
    EXPECT_EQ(spy->closes, 1);
}

TEST(ProjectionTest, ChildOpenErrorIsReturned)
{
    Table const users = fixtures::usersTable();
    auto fake = std::make_unique<FakeOperator>(users.schema(), std::vector<Batch> {});
    fake->failOpen = true;
    ProjectionOperator projection { std::move(fake), Names { "name" } };

    EXPECT_EQ(openCode(projection), StatusCode::Internal);
}
