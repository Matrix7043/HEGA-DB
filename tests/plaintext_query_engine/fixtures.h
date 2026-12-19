#ifndef PLAINTEXT_QUERY_ENGINE_TESTS_FIXTURES_H
#define PLAINTEXT_QUERY_ENGINE_TESTS_FIXTURES_H

// Shared test data with KNOWN ANSWERS (plan step 4, provided by Claude).
//
// Every test from step 5 on builds its input from these three tables. The data
// is small enough to check by hand, and the "Known answers" comments below are
// the expected results later tests assert. If you change a row, update the
// answers AND every test that relies on them.
//
// Each function returns a fresh Table by value (moved out, learncpp 16.5), so
// tests can modify their copy freely.

#include <hegadb/plaintext_query_engine/DataType.h>
#include <hegadb/plaintext_query_engine/Schema.h>
#include <hegadb/plaintext_query_engine/Status.h>
#include <hegadb/plaintext_query_engine/Table.h>
#include <hegadb/plaintext_query_engine/Value.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <string>
#include <variant>
#include <vector>

namespace hegadb::plaintext::fixtures {

// ---------------------------------------------------------------------------
// Helpers: a fixture that can't be built is a test failure, not a crash.
// ---------------------------------------------------------------------------

inline Schema makeSchema(std::vector<ColumnDef> const& columns)
{
    Schema schema;
    for (ColumnDef const& column : columns) {
        Status const status = schema.addColumn(column);
        if (!status.ok()) {
            ADD_FAILURE() << "fixture schema rejected column '" << column.name << "': " << status.message();
        }
    }
    return schema;
}

inline void appendRows(Table& table, std::vector<std::vector<Value>> const& rows)
{
    for (std::vector<Value> const& row : rows) {
        Status const status = table.appendRow(row);
        if (!status.ok()) {
            ADD_FAILURE() << "fixture table '" << table.name() << "' rejected a row: " << status.message();
        }
    }
}

// ---------------------------------------------------------------------------
// employees: 10 rows
//
//   id | age | salary    | dept
//  ----+-----+-----------+-------------
//    1 |  34 |  85000.0  | Engineering
//    2 |  28 |  62000.0  | Marketing
//    3 |  45 | 120000.0  | Engineering
//    4 |  23 |  48000.0  | Sales
//    5 |  39 |  95000.0  | Engineering
//    6 |  31 |  58000.0  | Sales
//    7 |  52 | 110000.0  | Management
//    8 |  26 |  51000.5  | Marketing
//    9 |  30 |  72000.0  | Sales
//   10 |  41 |  99000.0  | Engineering
//
// Types: id Integer, age Integer, salary Float, dept String.
//
// Known answers:
//   dept = 'Engineering'  -> 4 rows (ids 1, 3, 5, 10)
//   dept = 'Sales'        -> 3 rows (ids 4, 6, 9)
//   age > 30              -> 6 rows (ids 1, 3, 5, 6, 7, 10)
//   age = 30              -> 1 row  (id 9)
//   salary >= 100000      -> 2 rows (ids 3, 7)   (Float column vs Integer literal)
//   salary = 51000.5      -> 1 row  (id 8)       (the only non-whole salary)
// ---------------------------------------------------------------------------

inline constexpr std::size_t kEmployeesRows = 10;

inline Table employeesTable()
{
    Table table { "employees",
        makeSchema({
            { "id", DataType::Integer },
            { "age", DataType::Integer },
            { "salary", DataType::Float },
            { "dept", DataType::String },
        }) };

    appendRows(table,
        {
            { 1, 34, 85000.0, "Engineering" },
            { 2, 28, 62000.0, "Marketing" },
            { 3, 45, 120000.0, "Engineering" },
            { 4, 23, 48000.0, "Sales" },
            { 5, 39, 95000.0, "Engineering" },
            { 6, 31, 58000.0, "Sales" },
            { 7, 52, 110000.0, "Management" },
            { 8, 26, 51000.5, "Marketing" },
            { 9, 30, 72000.0, "Sales" },
            { 10, 41, 99000.0, "Engineering" },
        });
    return table;
}

// ---------------------------------------------------------------------------
// reportEmployees: 10 rows, the worked example of report Table 4.2 (step 5)
//
//   id | age
//  ----+-----
//    1 |  25
//    2 |  32
//    3 |  30
//    4 |  45
//    5 |  28
//    6 |  35
//    7 |  29
//    8 |  42
//    9 |  26
//   10 |  38
//
// Types: id Integer, age Integer. Its ages differ from employees() above, so
// it is kept as its own table: the report's numbers stay exactly as printed.
//
// Known answers (Table 4.2):
//   age >= 30                -> ids 2, 3, 4, 6, 8, 10
//   age <= 40                -> every id except 4 and 8
//   age >= 30 AND age <= 40  -> 4 rows (ids 2, 3, 6, 10)
// ---------------------------------------------------------------------------

inline constexpr std::size_t kReportEmployeesRows = 10;

inline Table reportEmployeesTable()
{
    Table table { "employees",
        makeSchema({
            { "id", DataType::Integer },
            { "age", DataType::Integer },
        }) };

    appendRows(table,
        {
            { 1, 25 },
            { 2, 32 },
            { 3, 30 },
            { 4, 45 },
            { 5, 28 },
            { 6, 35 },
            { 7, 29 },
            { 8, 42 },
            { 9, 26 },
            { 10, 38 },
        });
    return table;
}

// ---------------------------------------------------------------------------
// users: 4 rows
//
//   id | name  | active
//  ----+-------+--------
//    1 | alice | true
//    2 | bob   | false
//    3 | carol | true
//    4 | dave  | true
//
// Types: id Integer, name String, active Boolean.
//
// Known answers:
//   active = true   -> 3 rows (ids 1, 3, 4)
//   dave (id 4) has NO orders  (left-join / anti-join case)
// ---------------------------------------------------------------------------

inline constexpr std::size_t kUsersRows = 4;

inline Table usersTable()
{
    Table table { "users",
        makeSchema({
            { "id", DataType::Integer },
            { "name", DataType::String },
            { "active", DataType::Boolean },
        }) };

    appendRows(table,
        {
            { 1, "alice", true },
            { 2, "bob", false },
            { 3, "carol", true },
            { 4, "dave", true },
        });
    return table;
}

// ---------------------------------------------------------------------------
// orders: 6 rows
//
//   id  | user_id | amount
//  -----+---------+--------
//   101 |       1 |  25.5
//   102 |       1 | 100.0
//   103 |       3 |   7.25
//   104 |       2 |  60.0
//   105 |       3 |  42.0
//   106 |       9 |  15.0
//
// Types: id Integer, user_id Integer, amount Float.
//
// Known answers:
//   amount > 50                         -> 2 rows (ids 102, 104)
//   users JOIN orders ON id = user_id   -> 5 rows (106 has no user; dave has no orders)
//   orders per user: alice 2, bob 1, carol 2, dave 0
//   order 106 points at user 9, which does NOT exist (orphan row)
// ---------------------------------------------------------------------------

inline constexpr std::size_t kOrdersRows = 6;

inline Table ordersTable()
{
    Table table { "orders",
        makeSchema({
            { "id", DataType::Integer },
            { "user_id", DataType::Integer },
            { "amount", DataType::Float },
        }) };

    appendRows(table,
        {
            { 101, 1, 25.5 },
            { 102, 1, 100.0 },
            { 103, 3, 7.25 },
            { 104, 2, 60.0 },
            { 105, 3, 42.0 },
            { 106, 9, 15.0 },
        });
    return table;
}

// ---------------------------------------------------------------------------
// people: 5 rows, with NULLs (step 8)
//
//   id | age  | name  | active
//  ----+------+-------+--------
//    1 |   25 | 'ann' | true
//    2 | NULL | 'ben' | false
//    3 |   35 | NULL  | NULL
//    4 |   40 | 'dee' | true
//    5 | NULL | NULL  | true
//
// Types: id Integer NOT NULL, age Integer, name String, active Boolean
// (the last three nullable).
//
// Known answers (only rows where the condition is TRUE pass; NULL makes a
// comparison unknown):
//   age > 30                              -> ids 3, 4
//   NOT (age > 30)                        -> id 1        (2 and 5: NOT unknown is unknown)
//   age > 30 OR age <= 30                 -> ids 1, 3, 4 (not a tautology with NULLs)
//   active = true OR age > 30             -> ids 1, 3, 4, 5 (5: TRUE OR unknown = TRUE)
//   active = true AND age > 30            -> id 4        (5: TRUE AND unknown = unknown)
//   NOT (active = true AND age > 30)      -> ids 1, 2    (2: FALSE AND unknown = FALSE)
//   name != 'ben'                         -> ids 1, 4
// ---------------------------------------------------------------------------

inline constexpr std::size_t kPeopleRows = 5;

// The NULL value, spelled out (not Value {}), so the fixtures don't depend on
// where std::monostate sits in the variant.
inline Value const kNull { std::monostate {} };

inline Table peopleTable()
{
    Table table { "people",
        makeSchema({
            { "id", DataType::Integer, false },
            { "age", DataType::Integer },
            { "name", DataType::String },
            { "active", DataType::Boolean },
        }) };

    appendRows(table,
        {
            { 1, 25, "ann", true },
            { 2, kNull, "ben", false },
            { 3, 35, kNull, kNull },
            { 4, 40, "dee", true },
            { 5, kNull, kNull, true },
        });
    return table;
}

} // namespace hegadb::plaintext::fixtures

#endif // PLAINTEXT_QUERY_ENGINE_TESTS_FIXTURES_H
