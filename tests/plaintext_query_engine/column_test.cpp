// Tests for Column (step 4): one column's values, all of one type.

#include <hegadb/plaintext_query_engine/Column.h>
#include <hegadb/plaintext_query_engine/DataType.h>
#include <hegadb/plaintext_query_engine/Status.h>
#include <hegadb/plaintext_query_engine/Value.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <type_traits>
#include <vector>

using hegadb::plaintext::Column;
using hegadb::plaintext::DataType;
using hegadb::plaintext::Status;
using hegadb::plaintext::StatusCode;
using hegadb::plaintext::Value;

namespace {

// A Column is built from its type, explicitly: `Column c = DataType::Integer;`
// would hide what's happening (learncpp 14.16 preview).
static_assert(std::is_constructible_v<Column, DataType>, "Column must be constructible from a DataType");
static_assert(!std::is_convertible_v<DataType, Column>, "the Column(DataType) constructor must be explicit");

// Read-only members are const (learncpp 14.4).
static_assert(std::is_same_v<decltype(std::declval<Column const&>().type()), DataType>,
    "type() must be const and return DataType");
static_assert(std::is_same_v<decltype(std::declval<Column const&>().size()), std::size_t>,
    "size() must be const and return std::size_t");
static_assert(std::is_same_v<decltype(std::declval<Column const&>().at(std::size_t {})), Value const&>,
    "at() must be const and return Value const&");
static_assert(std::is_same_v<decltype(std::declval<Column const&>().values()), std::vector<Value> const&>,
    "values() must be const and return std::vector<Value> const&");
static_assert(std::is_same_v<decltype(std::declval<Column&>().append(std::declval<Value>())), Status>,
    "append() must return Status");

} // namespace

TEST(ColumnTest, StartsEmptyWithItsType)
{
    Column const column { DataType::String };

    EXPECT_EQ(column.type(), DataType::String);
    EXPECT_EQ(column.size(), 0u);
    EXPECT_TRUE(column.values().empty());
}

TEST(ColumnTest, AppendOfTheRightTypeSucceeds)
{
    Column column { DataType::Integer };

    EXPECT_TRUE(column.append(Value { std::int64_t { 7 } }).ok());
    EXPECT_TRUE(column.append(Value { std::int64_t { -3 } }).ok());

    ASSERT_EQ(column.size(), 2u);
    EXPECT_EQ(column.at(0), Value { std::int64_t { 7 } });
    EXPECT_EQ(column.at(1), Value { std::int64_t { -3 } });
}

TEST(ColumnTest, ValuesKeepAppendOrder)
{
    Column column { DataType::String };
    ASSERT_TRUE(column.append(Value { std::string { "a" } }).ok());
    ASSERT_TRUE(column.append(Value { std::string { "b" } }).ok());
    ASSERT_TRUE(column.append(Value { std::string { "c" } }).ok());

    std::vector<Value> const expected { std::string { "a" }, std::string { "b" }, std::string { "c" } };
    EXPECT_EQ(column.values(), expected);
}

TEST(ColumnTest, WrongTypeReturnsTypeMismatch)
{
    Column column { DataType::Integer };

    Status const status = column.append(Value { std::string { "42" } });

    EXPECT_EQ(status.code(), StatusCode::TypeMismatch);
}

TEST(ColumnTest, RejectedValueIsNotStored)
{
    Column column { DataType::Boolean };
    ASSERT_TRUE(column.append(Value { true }).ok());

    static_cast<void>(column.append(Value { std::int64_t { 1 } }));

    ASSERT_EQ(column.size(), 1u);
    EXPECT_EQ(column.at(0), Value { true });
}

TEST(ColumnTest, IntegerIsNotAcceptedByAFloatColumn)
{
    // No implicit conversions (docs/interface.md, Types): an Integer value is
    // a type mismatch in a Float column, even though 3 "fits" in a double.
    Column column { DataType::Float };

    EXPECT_EQ(column.append(Value { std::int64_t { 3 } }).code(), StatusCode::TypeMismatch);
    EXPECT_TRUE(column.append(Value { 3.0 }).ok());
    EXPECT_EQ(column.size(), 1u);
}

TEST(ColumnTest, EveryTypeAcceptsOnlyItself)
{
    struct Case {
        DataType type;
        Value good;
    };
    Case const cases[] = {
        { DataType::Integer, Value { std::int64_t { 1 } } },
        { DataType::Float, Value { 1.5 } },
        { DataType::String, Value { std::string { "x" } } },
        { DataType::Boolean, Value { false } },
    };

    for (Case const& columnCase : cases) {
        for (Case const& valueCase : cases) {
            Column column { columnCase.type };
            bool const sameType = columnCase.type == valueCase.type;

            EXPECT_EQ(column.append(valueCase.good).ok(), sameType)
                << "column type #" << static_cast<int>(columnCase.type)
                << ", value type #" << static_cast<int>(valueCase.type);
        }
    }
}

#ifndef NDEBUG
TEST(ColumnDeathTest, AtOutOfRangeTripsTheAssert)
{
    Column column { DataType::Integer };
    ASSERT_TRUE(column.append(Value { std::int64_t { 1 } }).ok());

    EXPECT_DEATH(static_cast<void>(column.at(1)), "");
}
#endif
