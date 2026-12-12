// Tests for Table (step 4): a named set of equal-length columns described by
// a Schema.

#include "fixtures.h"

#include <hegadb/plaintext_query_engine/Column.h>
#include <hegadb/plaintext_query_engine/DataType.h>
#include <hegadb/plaintext_query_engine/Result.h>
#include <hegadb/plaintext_query_engine/Schema.h>
#include <hegadb/plaintext_query_engine/Status.h>
#include <hegadb/plaintext_query_engine/Table.h>
#include <hegadb/plaintext_query_engine/Value.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

using hegadb::plaintext::Column;
using hegadb::plaintext::DataType;
using hegadb::plaintext::Result;
using hegadb::plaintext::Schema;
using hegadb::plaintext::Status;
using hegadb::plaintext::StatusCode;
using hegadb::plaintext::Table;
using hegadb::plaintext::Value;
using hegadb::plaintext::fixtures::makeSchema;

namespace {

static_assert(std::is_constructible_v<Table, std::string, Schema>, "Table must be built from a name and a Schema");

static_assert(std::is_same_v<decltype(std::declval<Table const&>().name()), std::string const&>,
    "name() must be const and return std::string const&");
static_assert(std::is_same_v<decltype(std::declval<Table const&>().schema()), Schema const&>,
    "schema() must be const and return Schema const&");
static_assert(std::is_same_v<decltype(std::declval<Table const&>().rowCount()), std::size_t>,
    "rowCount() must be const and return std::size_t");
static_assert(std::is_same_v<decltype(std::declval<Table const&>().column(std::declval<std::string const&>())),
                  Result<Column const*>>,
    "column(name) must be const and return Result<Column const*>");
static_assert(
    std::is_same_v<decltype(std::declval<Table&>().appendRow(std::declval<std::vector<Value> const&>())), Status>,
    "appendRow() must return Status");
static_assert(std::is_same_v<decltype(std::declval<Table const&>().row(std::size_t { 0 })), std::vector<Value>>,
    "row(index) must be const and return the row by value (step 6)");

// people(id Integer, name String, score Float)
Table makePeople()
{
    return Table { "people",
        makeSchema({
            { "id", DataType::Integer },
            { "name", DataType::String },
            { "score", DataType::Float },
        }) };
}

// Every column of the table, looked up through the public API.
std::vector<Column const*> allColumns(Table const& table)
{
    std::vector<Column const*> columns;
    for (std::size_t i = 0; i < table.schema().size(); ++i) {
        Result<Column const*> const column = table.column(table.schema().column(i).name);
        EXPECT_TRUE(column.ok()) << "schema column '" << table.schema().column(i).name << "' has no Column";
        if (column.ok()) {
            columns.push_back(column.value());
        }
    }
    return columns;
}

// The table invariant: every column has rowCount() values.
void expectEqualLengths(Table const& table)
{
    for (Column const* column : allColumns(table)) {
        EXPECT_EQ(column->size(), table.rowCount());
    }
}

} // namespace

// ---------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------

TEST(TableTest, NewTableHasNameSchemaAndNoRows)
{
    Table const table = makePeople();

    EXPECT_EQ(table.name(), "people");
    EXPECT_EQ(table.schema().size(), 3u);
    EXPECT_EQ(table.rowCount(), 0u);
}

TEST(TableTest, EachSchemaColumnGetsAnEmptyColumnOfItsType)
{
    Table const table = makePeople();

    Result<Column const*> const score = table.column("score");

    ASSERT_TRUE(score.ok());
    ASSERT_NE(score.value(), nullptr);
    EXPECT_EQ(score.value()->type(), DataType::Float);
    EXPECT_EQ(score.value()->size(), 0u);
}

// ---------------------------------------------------------------------------
// appendRow
// ---------------------------------------------------------------------------

TEST(TableTest, AppendRowAddsOneValuePerColumn)
{
    Table table = makePeople();

    ASSERT_TRUE(table.appendRow({ 1, "ann", 9.5 }).ok());
    ASSERT_TRUE(table.appendRow({ 2, "ben", 7.0 }).ok());

    EXPECT_EQ(table.rowCount(), 2u);
    expectEqualLengths(table);

    Result<Column const*> const name = table.column("name");
    ASSERT_TRUE(name.ok());
    EXPECT_EQ(name.value()->at(0), Value { std::string { "ann" } });
    EXPECT_EQ(name.value()->at(1), Value { std::string { "ben" } });
}

TEST(TableTest, TooFewValuesIsRejected)
{
    Table table = makePeople();

    Status const status = table.appendRow({ 1, "ann" });

    EXPECT_EQ(status.code(), StatusCode::InvalidArgument);
    EXPECT_EQ(table.rowCount(), 0u);
    expectEqualLengths(table);
}

TEST(TableTest, TooManyValuesIsRejected)
{
    Table table = makePeople();

    Status const status = table.appendRow({ 1, "ann", 9.5, true });

    EXPECT_EQ(status.code(), StatusCode::InvalidArgument);
    EXPECT_EQ(table.rowCount(), 0u);
    expectEqualLengths(table);
}

TEST(TableTest, WrongTypeIsRejected)
{
    Table table = makePeople();

    Status const status = table.appendRow({ 1, "ann", std::string { "high" } });

    EXPECT_EQ(status.code(), StatusCode::TypeMismatch);
    EXPECT_EQ(table.rowCount(), 0u);
}

TEST(TableTest, RejectedRowChangesNoColumn)
{
    // The bad value is in the LAST column. A naive appendRow would have
    // already appended to "id" and "name" before noticing, leaving the
    // columns with different lengths. The row must go in whole or not at all.
    Table table = makePeople();
    ASSERT_TRUE(table.appendRow({ 1, "ann", 9.5 }).ok());

    static_cast<void>(table.appendRow({ 2, "ben", std::int64_t { 7 } })); // Integer in Float column

    EXPECT_EQ(table.rowCount(), 1u);
    expectEqualLengths(table);
}

TEST(TableTest, TypeErrorMessageNamesTheColumnButNotTheValue)
{
    // docs/interface.md, Errors > Messages: names yes, cell values never.
    Table table = makePeople();

    Status const status = table.appendRow({ 1, std::int64_t { 424242 }, 9.5 });

    ASSERT_EQ(status.code(), StatusCode::TypeMismatch);
    EXPECT_NE(status.message().find("name"), std::string::npos)
        << "message should name the column, got: " << status.message();
    EXPECT_EQ(status.message().find("424242"), std::string::npos)
        << "message must not contain the cell value, got: " << status.message();
}

TEST(TableTest, ColumnsStayEqualLengthAfterMixedAppends)
{
    Table table = makePeople();

    static_cast<void>(table.appendRow({ 1, "ann", 9.5 }));
    static_cast<void>(table.appendRow({ 2 }));
    static_cast<void>(table.appendRow({ 3, "cat", 8.0 }));
    static_cast<void>(table.appendRow({ "4", "dan", 1.0 }));
    static_cast<void>(table.appendRow({ 5, "eve", 6.5 }));

    EXPECT_EQ(table.rowCount(), 3u);
    expectEqualLengths(table);
}

TEST(TableTest, TableWithoutColumnsRejectsRows)
{
    Table table { "empty", Schema {} };

    EXPECT_EQ(table.appendRow({}).code(), StatusCode::InvalidArgument);
    EXPECT_EQ(table.rowCount(), 0u);
}

// ---------------------------------------------------------------------------
// column(name)
// ---------------------------------------------------------------------------

TEST(TableTest, MissingColumnReturnsNotFoundNamingIt)
{
    Table const table = makePeople();

    Result<Column const*> const column = table.column("age");

    ASSERT_FALSE(column.ok());
    EXPECT_EQ(column.status().code(), StatusCode::NotFound);
    EXPECT_NE(column.status().message().find("age"), std::string::npos)
        << "message should name the missing column, got: " << column.status().message();
}

TEST(TableTest, ColumnLookupIsCaseSensitive)
{
    Table const table = makePeople();

    EXPECT_TRUE(table.column("name").ok());
    EXPECT_EQ(table.column("Name").status().code(), StatusCode::NotFound);
}

// ---------------------------------------------------------------------------
// Value semantics (learncpp 16.5)
// ---------------------------------------------------------------------------

TEST(TableTest, ReturnedByValueKeepsItsRows)
{
    // makeFilled builds a Table locally and returns it: the caller gets the
    // whole table (moved out, not copied value by value).
    auto makeFilled = []() {
        Table table = makePeople();
        EXPECT_TRUE(table.appendRow({ 1, "ann", 9.5 }).ok());
        return table;
    };

    Table const table = makeFilled();

    EXPECT_EQ(table.rowCount(), 1u);
    expectEqualLengths(table);
}

TEST(TableTest, CopiesAreIndependent)
{
    Table original = makePeople();
    ASSERT_TRUE(original.appendRow({ 1, "ann", 9.5 }).ok());

    Table copy = original;
    ASSERT_TRUE(copy.appendRow({ 2, "ben", 7.0 }).ok());

    EXPECT_EQ(original.rowCount(), 1u);
    EXPECT_EQ(copy.rowCount(), 2u);
}

// ---------------------------------------------------------------------------
// row(index), added in step 6: one row as a Row, read across the columns
// ---------------------------------------------------------------------------

TEST(TableTest, RowReadsOneValuePerColumnInSchemaOrder)
{
    Table const employees = hegadb::plaintext::fixtures::employeesTable();

    EXPECT_EQ(employees.row(0), (std::vector<Value> { std::int64_t { 1 }, std::int64_t { 34 }, 85000.0, std::string { "Engineering" } }));
    EXPECT_EQ(employees.row(9), (std::vector<Value> { std::int64_t { 10 }, std::int64_t { 41 }, 99000.0, std::string { "Engineering" } }));
}

TEST(TableTest, RowRoundTripsThroughAppendRow)
{
    Table const source = hegadb::plaintext::fixtures::usersTable();
    Table copy { "copy", source.schema() };

    for (std::size_t i = 0; i < source.rowCount(); ++i) {
        ASSERT_TRUE(copy.appendRow(source.row(i)).ok()) << "row " << i;
    }

    ASSERT_EQ(copy.rowCount(), source.rowCount());
    for (std::size_t i = 0; i < source.rowCount(); ++i) {
        EXPECT_EQ(copy.row(i), source.row(i)) << "row " << i;
    }
}
