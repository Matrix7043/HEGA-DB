// Tests that the shared fixtures (fixtures.h) load, with the expected shape
// and the spot values later steps rely on.

#include "fixtures.h"

#include <hegadb/plaintext_query_engine/Column.h>
#include <hegadb/plaintext_query_engine/DataType.h>
#include <hegadb/plaintext_query_engine/Result.h>
#include <hegadb/plaintext_query_engine/Table.h>
#include <hegadb/plaintext_query_engine/Value.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

using hegadb::plaintext::Column;
using hegadb::plaintext::DataType;
using hegadb::plaintext::Result;
using hegadb::plaintext::Table;
using hegadb::plaintext::Value;
namespace fixtures = hegadb::plaintext::fixtures;

namespace {

// Name and type of every column, in order.
void expectColumns(Table const& table, std::vector<std::pair<std::string, DataType>> const& expected)
{
    ASSERT_EQ(table.schema().size(), expected.size()) << "table '" << table.name() << "'";
    for (std::size_t i = 0; i < expected.size(); ++i) {
        EXPECT_EQ(table.schema().column(i).name, expected[i].first) << "column #" << i;
        EXPECT_EQ(table.schema().column(i).type, expected[i].second) << "column #" << i;

        Result<Column const*> const column = table.column(expected[i].first);
        ASSERT_TRUE(column.ok()) << column.status().message();
        EXPECT_EQ(column.value()->size(), table.rowCount()) << "column '" << expected[i].first << "'";
    }
}

Value cell(Table const& table, std::string const& columnName, std::size_t row)
{
    Result<Column const*> const column = table.column(columnName);
    EXPECT_TRUE(column.ok()) << column.status().message();
    return column.ok() ? column.value()->at(row) : Value {};
}

} // namespace

TEST(FixturesTest, EmployeesLoads)
{
    Table const employees = fixtures::employeesTable();

    EXPECT_EQ(employees.name(), "employees");
    EXPECT_EQ(employees.rowCount(), fixtures::kEmployeesRows);
    EXPECT_EQ(employees.rowCount(), 10u);
    expectColumns(employees,
        {
            { "id", DataType::Integer },
            { "age", DataType::Integer },
            { "salary", DataType::Float },
            { "dept", DataType::String },
        });

    EXPECT_EQ(cell(employees, "id", 0), Value { std::int64_t { 1 } });
    EXPECT_EQ(cell(employees, "salary", 7), Value { 51000.5 });
    EXPECT_EQ(cell(employees, "dept", 9), Value { std::string { "Engineering" } });
}

TEST(FixturesTest, ReportEmployeesLoads)
{
    Table const employees = fixtures::reportEmployeesTable();

    EXPECT_EQ(employees.name(), "employees");
    EXPECT_EQ(employees.rowCount(), fixtures::kReportEmployeesRows);
    EXPECT_EQ(employees.rowCount(), 10u);
    expectColumns(employees,
        {
            { "id", DataType::Integer },
            { "age", DataType::Integer },
        });

    EXPECT_EQ(cell(employees, "age", 0), Value { std::int64_t { 25 } });
    EXPECT_EQ(cell(employees, "age", 9), Value { std::int64_t { 38 } });
}

TEST(FixturesTest, UsersLoads)
{
    Table const users = fixtures::usersTable();

    EXPECT_EQ(users.name(), "users");
    EXPECT_EQ(users.rowCount(), fixtures::kUsersRows);
    EXPECT_EQ(users.rowCount(), 4u);
    expectColumns(users,
        {
            { "id", DataType::Integer },
            { "name", DataType::String },
            { "active", DataType::Boolean },
        });

    EXPECT_EQ(cell(users, "name", 3), Value { std::string { "dave" } });
    EXPECT_EQ(cell(users, "active", 1), Value { false });
}

TEST(FixturesTest, OrdersLoads)
{
    Table const orders = fixtures::ordersTable();

    EXPECT_EQ(orders.name(), "orders");
    EXPECT_EQ(orders.rowCount(), fixtures::kOrdersRows);
    EXPECT_EQ(orders.rowCount(), 6u);
    expectColumns(orders,
        {
            { "id", DataType::Integer },
            { "user_id", DataType::Integer },
            { "amount", DataType::Float },
        });

    EXPECT_EQ(cell(orders, "user_id", 5), Value { std::int64_t { 9 } }); // the orphan order
    EXPECT_EQ(cell(orders, "amount", 2), Value { 7.25 });
}

TEST(FixturesTest, EachCallReturnsAFreshTable)
{
    Table first = fixtures::usersTable();
    ASSERT_TRUE(first.appendRow({ 5, "erin", false }).ok());

    Table const second = fixtures::usersTable();

    EXPECT_EQ(first.rowCount(), 5u);
    EXPECT_EQ(second.rowCount(), 4u);
}
