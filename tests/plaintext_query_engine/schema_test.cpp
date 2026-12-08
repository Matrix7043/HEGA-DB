// Tests for Schema (step 3): the ordered list of a table's column names and
// types, with unique (case-sensitive) names.

#include <hegadb/plaintext_query_engine/DataType.h>
#include <hegadb/plaintext_query_engine/Schema.h>
#include <hegadb/plaintext_query_engine/Status.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <optional>
#include <string>
#include <type_traits>

using hegadb::plaintext::ColumnDef;
using hegadb::plaintext::DataType;
using hegadb::plaintext::Schema;
using hegadb::plaintext::Status;
using hegadb::plaintext::StatusCode;

namespace {

// ColumnDef is a plain aggregate (learncpp 13.7, 13.8): two public members.
static_assert(std::is_aggregate_v<ColumnDef>, "ColumnDef must be a plain struct");

// The read-only members are const member functions (learncpp 14.4).
static_assert(std::is_same_v<decltype(std::declval<Schema const&>().indexOf(std::declval<std::string const&>())),
                  std::optional<std::size_t>>,
    "indexOf must be const and return std::optional<std::size_t>");
static_assert(std::is_same_v<decltype(std::declval<Schema const&>().size()), std::size_t>,
    "size must be const and return std::size_t");
static_assert(std::is_same_v<decltype(std::declval<Schema const&>().column(std::size_t {})), ColumnDef const&>,
    "column must be const and return ColumnDef const&");
static_assert(std::is_same_v<decltype(std::declval<Schema&>().addColumn(std::declval<ColumnDef const&>())), Status>,
    "addColumn must return Status");

// A schema with three columns, in this order.
Schema makeStudents()
{
    Schema schema;
    EXPECT_TRUE(schema.addColumn({ "id", DataType::Integer }).ok());
    EXPECT_TRUE(schema.addColumn({ "name", DataType::String }).ok());
    EXPECT_TRUE(schema.addColumn({ "grade", DataType::Float }).ok());
    return schema;
}

} // namespace

TEST(SchemaTest, StartsEmpty)
{
    Schema const schema;

    EXPECT_EQ(schema.size(), 0u);
    EXPECT_EQ(schema.indexOf("id"), std::nullopt);
}

TEST(SchemaTest, AddColumnSucceedsAndKeepsOrder)
{
    Schema const schema = makeStudents();

    ASSERT_EQ(schema.size(), 3u);
    EXPECT_EQ(schema.column(0).name, "id");
    EXPECT_EQ(schema.column(0).type, DataType::Integer);
    EXPECT_EQ(schema.column(1).name, "name");
    EXPECT_EQ(schema.column(1).type, DataType::String);
    EXPECT_EQ(schema.column(2).name, "grade");
    EXPECT_EQ(schema.column(2).type, DataType::Float);
}

TEST(SchemaTest, IndexOfFindsEachColumnAtItsPosition)
{
    Schema const schema = makeStudents();

    EXPECT_EQ(schema.indexOf("id"), std::optional<std::size_t> { 0 });
    EXPECT_EQ(schema.indexOf("name"), std::optional<std::size_t> { 1 });
    EXPECT_EQ(schema.indexOf("grade"), std::optional<std::size_t> { 2 });
}

TEST(SchemaTest, IndexOfReturnsNulloptForAMissingColumn)
{
    Schema const schema = makeStudents();

    EXPECT_EQ(schema.indexOf("age"), std::nullopt);
    EXPECT_EQ(schema.indexOf(""), std::nullopt);
}

TEST(SchemaTest, DuplicateColumnReturnsAlreadyExists)
{
    Schema schema = makeStudents();

    Status const status = schema.addColumn({ "name", DataType::Integer });

    EXPECT_EQ(status.code(), StatusCode::AlreadyExists);
    EXPECT_NE(status.message().find("name"), std::string::npos)
        << "the message should name the duplicate column, got: " << status.message();
}

TEST(SchemaTest, RejectedDuplicateLeavesSchemaUnchanged)
{
    Schema schema = makeStudents();

    static_cast<void>(schema.addColumn({ "name", DataType::Integer }));

    ASSERT_EQ(schema.size(), 3u);
    EXPECT_EQ(schema.column(1).type, DataType::String) << "the original column must not be overwritten";
}

TEST(SchemaTest, NamesAreCaseSensitive)
{
    // Case rule (docs/interface.md): names match exactly, like the catalog's
    // TableSchema::findColumn. "Name" and "name" are different columns.
    Schema schema = makeStudents();

    EXPECT_TRUE(schema.addColumn({ "Name", DataType::String }).ok());
    EXPECT_EQ(schema.indexOf("Name"), std::optional<std::size_t> { 3 });
    EXPECT_EQ(schema.indexOf("name"), std::optional<std::size_t> { 1 });
    EXPECT_EQ(schema.indexOf("NAME"), std::nullopt);
}

TEST(SchemaTest, EmptyNameReturnsInvalidArgument)
{
    Schema schema;

    Status const status = schema.addColumn({ "", DataType::Integer });

    EXPECT_EQ(status.code(), StatusCode::InvalidArgument);
    EXPECT_EQ(schema.size(), 0u);
}

TEST(SchemaTest, CopiesAreIndependent)
{
    Schema const original = makeStudents();
    Schema copy = original;

    ASSERT_TRUE(copy.addColumn({ "age", DataType::Integer }).ok());

    EXPECT_EQ(original.size(), 3u);
    EXPECT_EQ(copy.size(), 4u);
}

#ifndef NDEBUG
TEST(SchemaDeathTest, ColumnOutOfRangeTripsTheAssert)
{
    Schema const schema = makeStudents();

    EXPECT_DEATH(static_cast<void>(schema.column(3)), "");
}
#endif
