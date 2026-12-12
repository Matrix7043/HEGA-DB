// Tests for Batch and the Operator interface (step 6). Each operator has its
// own test file; this one checks the shared contract.

#include "fixtures.h"
#include "operator_helpers.h"

#include <hegadb/plaintext_query_engine/Batch.h>
#include <hegadb/plaintext_query_engine/FilterOperator.h>
#include <hegadb/plaintext_query_engine/Operator.h>
#include <hegadb/plaintext_query_engine/ProjectionOperator.h>
#include <hegadb/plaintext_query_engine/Result.h>
#include <hegadb/plaintext_query_engine/ScanOperator.h>
#include <hegadb/plaintext_query_engine/Schema.h>
#include <hegadb/plaintext_query_engine/Status.h>
#include <hegadb/plaintext_query_engine/Table.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

using hegadb::plaintext::Batch;
using hegadb::plaintext::FilterOperator;
using hegadb::plaintext::Operator;
using hegadb::plaintext::ProjectionOperator;
using hegadb::plaintext::Result;
using hegadb::plaintext::ScanOperator;
using hegadb::plaintext::Schema;
using hegadb::plaintext::Status;
using hegadb::plaintext::Table;
using hegadb::plaintext::test_support::FakeOperator;
namespace fixtures = hegadb::plaintext::fixtures;

namespace {

// ---------------------------------------------------------------------------
// Batch: a slice of rows plus where each row came from
// ---------------------------------------------------------------------------

static_assert(std::is_aggregate_v<Batch>, "Batch must be a plain struct (an aggregate)");
static_assert(std::is_same_v<decltype(Batch::rows), Table>, "Batch::rows must be a Table");
static_assert(std::is_same_v<decltype(Batch::sourceRows), std::vector<std::size_t>>,
    "Batch::sourceRows must be std::vector<std::size_t>");
static_assert(std::is_nothrow_move_constructible_v<Batch>, "Batch must be cheap to move");

// ---------------------------------------------------------------------------
// Operator: an interface (learncpp 25.7)
// ---------------------------------------------------------------------------

static_assert(std::is_abstract_v<Operator>, "Operator must have pure virtual functions (= 0)");
static_assert(std::has_virtual_destructor_v<Operator>,
    "Operator needs a virtual destructor: operators are deleted through unique_ptr<Operator> (learncpp 25.4)");

static_assert(std::is_same_v<decltype(std::declval<Operator&>().open()), Status>, "open() must return Status");
static_assert(std::is_same_v<decltype(std::declval<Operator&>().next()), Result<std::optional<Batch>>>,
    "next() must return Result<std::optional<Batch>>");
static_assert(std::is_same_v<decltype(std::declval<Operator&>().close()), void>, "close() must return void");
static_assert(std::is_same_v<decltype(std::declval<Operator const&>().outputSchema()), Schema const&>,
    "outputSchema() must be const and return Schema const&");

// Every concrete operator IS-AN Operator (learncpp 24.1).
static_assert(std::is_base_of_v<Operator, ScanOperator>, "ScanOperator must derive from Operator");
static_assert(std::is_base_of_v<Operator, FilterOperator>, "FilterOperator must derive from Operator");
static_assert(std::is_base_of_v<Operator, ProjectionOperator>, "ProjectionOperator must derive from Operator");
static_assert(!std::is_abstract_v<ScanOperator> && !std::is_abstract_v<FilterOperator>
        && !std::is_abstract_v<ProjectionOperator>,
    "a concrete operator must override every pure virtual function");

} // namespace

TEST(OperatorTest, BatchPairsEachRowWithItsSourceRow)
{
    Table rows { "employees", fixtures::reportEmployeesTable().schema() };
    ASSERT_TRUE(rows.appendRow({ 2, 32 }).ok());
    ASSERT_TRUE(rows.appendRow({ 3, 30 }).ok());

    Batch const batch { std::move(rows), { 1, 2 } };

    EXPECT_EQ(batch.rows.rowCount(), 2u);
    EXPECT_EQ(batch.sourceRows, (std::vector<std::size_t> { 1, 2 }));
}

TEST(OperatorTest, AnyOperatorWorksThroughABaseReference)
{
    // drain() only knows Operator&. Calls go to the real (derived) functions:
    // that's what virtual means (learncpp 25.2).
    FakeOperator fake { fixtures::usersTable().schema(), {} };
    Operator& op = fake;

    EXPECT_TRUE(hegadb::plaintext::test_support::drain(op).empty());
    EXPECT_EQ(fake.opens, 1);
    EXPECT_EQ(fake.closes, 1);
}

TEST(OperatorTest, OperatorsAreOwnedThroughUniquePtrToTheBase)
{
    // A parent holds its child as unique_ptr<Operator>: no slicing (25.9),
    // and the virtual destructor destroys the whole derived object (25.4).
    Table const users = fixtures::usersTable();
    std::unique_ptr<Operator> op = std::make_unique<ScanOperator>(users, 2);

    std::vector<Batch> const batches = hegadb::plaintext::test_support::drain(*op);

    EXPECT_EQ(hegadb::plaintext::test_support::batchSizes(batches), (std::vector<std::size_t> { 2, 2 }));
}
