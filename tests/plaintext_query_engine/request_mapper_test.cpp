// Plan step 10: EngineRequest -> Plan, Table -> EngineResultBatch, and the
// status codes. No server here.
//
// Contract: docs/interface.md, "Mapping requests to plans".

#include <hegadb/plaintext_query_engine/Engine.h>
#include <hegadb/plaintext_query_engine/Plan.h>
#include <hegadb/plaintext_query_engine/service/Config.h>
#include <hegadb/plaintext_query_engine/service/RequestMapper.h>

#include "fixtures.h"
#include "service_helpers.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace hegadb::plaintext;
using hegadb::transport::EngineDataType;
using hegadb::transport::EngineRequest;
using hegadb::transport::EngineResultBatch;
using hegadb::transport::EngineStatus;
using hegadb::transport::EngineStatusCode;
using hegadb::transport::EngineTable;
using hegadb::transport::EngineValue;
using service::Limits;
using service::toPlan;

EngineRequest requestWith(std::vector<EngineTable> tables)
{
    EngineRequest request;
    request.requestId = "r";
    request.tables = std::move(tables);
    return request;
}

EngineTable oneCell(EngineDataType type, EngineValue const& value, bool nullable = true)
{
    EngineTable table;
    table.name = "t";
    table.columns = { wire::column("c", type, nullable) };
    table.rows = { { value } };
    return table;
}

Status rejected(EngineRequest const& request, Limits const& limits = {})
{
    Result<Plan> const plan = toPlan(request, limits);
    EXPECT_FALSE(plan.ok()) << "expected toPlan to reject the request";
    return plan.status();
}

} // namespace

TEST(RequestMapperTest, TableKeepsSchemaAndRows)
{
    Table const people = fixtures::peopleTable(); // has NULLs and a NOT NULL column
    Result<Plan> const plan = toPlan(requestWith({ wire::table(people) }), Limits {});
    ASSERT_TRUE(plan.ok()) << plan.status().message();

    ASSERT_EQ(plan.value().tables.count("people"), 1U);
    Table const& mapped = plan.value().tables.at("people");
    EXPECT_EQ(mapped.name(), "people");
    ASSERT_EQ(mapped.schema().size(), people.schema().size());
    for (std::size_t i = 0; i < people.schema().size(); ++i) {
        EXPECT_EQ(mapped.schema().column(i).name, people.schema().column(i).name);
        EXPECT_EQ(mapped.schema().column(i).type, people.schema().column(i).type);
        EXPECT_EQ(mapped.schema().column(i).nullable, people.schema().column(i).nullable);
    }
    ASSERT_EQ(mapped.rowCount(), people.rowCount());
    for (std::size_t r = 0; r < people.rowCount(); ++r) {
        EXPECT_EQ(mapped.row(r), people.row(r)) << "row " << r;
    }
}

TEST(RequestMapperTest, EveryTypeIsMapped)
{
    Result<Plan> const plan = toPlan(requestWith({ wire::table(fixtures::employeesTable()), wire::table(fixtures::usersTable()) }), Limits {});
    ASSERT_TRUE(plan.ok()) << plan.status().message();
    EXPECT_EQ(plan.value().tables.at("employees").row(0), (Row { 1, 34, 85000.0, "Engineering" }));
    EXPECT_EQ(plan.value().tables.at("users").row(1), (Row { 2, "bob", false }));
}

TEST(RequestMapperTest, MasksJoinAndProjectionAreMapped)
{
    EngineRequest request = requestWith({ wire::table(fixtures::usersTable()), wire::table(fixtures::ordersTable()) });
    request.masks = { wire::mask("orders", { 0, 1, 0, 1, 0, 0 }) };
    request.join = wire::join("users", "id", "orders", "user_id");
    request.projection = { "users.name", "orders.id" };

    Result<Plan> const plan = toPlan(request, Limits {});
    ASSERT_TRUE(plan.ok()) << plan.status().message();
    ASSERT_EQ(plan.value().masks.size(), 1U);
    EXPECT_EQ(plan.value().masks.at("orders"), (Mask { 0, 1, 0, 1, 0, 0 }));
    ASSERT_TRUE(plan.value().join.has_value());
    EXPECT_EQ(plan.value().join->leftTable, "users");
    EXPECT_EQ(plan.value().join->leftColumn, "id");
    EXPECT_EQ(plan.value().join->rightTable, "orders");
    EXPECT_EQ(plan.value().join->rightColumn, "user_id");
    EXPECT_EQ(plan.value().projection, request.projection);
    EXPECT_TRUE(plan.value().predicates.empty());
}

TEST(RequestMapperTest, NoJoinStaysNoJoin)
{
    Result<Plan> const plan = toPlan(requestWith({ wire::table(fixtures::usersTable()) }), Limits {});
    ASSERT_TRUE(plan.ok());
    EXPECT_FALSE(plan.value().join.has_value());
}

TEST(RequestMapperTest, BatchSizeComesFromTheLimits)
{
    Limits limits;
    limits.batchSize = 7;
    Result<Plan> const plan = toPlan(requestWith({ wire::table(fixtures::usersTable()) }), limits);
    ASSERT_TRUE(plan.ok());
    EXPECT_EQ(plan.value().batchSize, 7U);
}

TEST(RequestMapperTest, ValidityFlagOffIsNullWhateverTheData)
{
    EngineValue off = wire::text("not even the right type");
    off.valid = false;
    Result<Plan> const plan = toPlan(requestWith({ oneCell(EngineDataType::Integer, off) }), Limits {});
    ASSERT_TRUE(plan.ok()) << plan.status().message();
    EXPECT_TRUE(isNull(plan.value().tables.at("t").row(0)[0]));
}

// ---------------------------------------------------------------------------
// What toPlan rejects
// ---------------------------------------------------------------------------

TEST(RequestMapperTest, NullInANotNullColumnIsATypeMismatch)
{
    EXPECT_EQ(rejected(requestWith({ oneCell(EngineDataType::Integer, wire::null(), false) })).code(), StatusCode::TypeMismatch);
}

TEST(RequestMapperTest, ValueOfTheWrongTypeIsATypeMismatchWithoutTheValue)
{
    Status const status = rejected(requestWith({ oneCell(EngineDataType::Integer, wire::text("secret")) }));
    EXPECT_EQ(status.code(), StatusCode::TypeMismatch);
    EXPECT_EQ(status.message().find("secret"), std::string::npos) << status.message();
}

TEST(RequestMapperTest, ValidValueWithoutDataIsInvalid)
{
    EngineValue broken;
    broken.valid = true;
    EXPECT_EQ(rejected(requestWith({ oneCell(EngineDataType::Integer, broken) })).code(), StatusCode::InvalidArgument);
}

TEST(RequestMapperTest, UnspecifiedColumnTypeIsInvalidAndNamed)
{
    Status const status = rejected(requestWith({ oneCell(EngineDataType::Unspecified, wire::null()) }));
    EXPECT_EQ(status.code(), StatusCode::InvalidArgument);
    EXPECT_NE(status.message().find("'c'"), std::string::npos) << status.message();
}

TEST(RequestMapperTest, RowOfTheWrongLengthIsInvalid)
{
    EngineTable table = oneCell(EngineDataType::Integer, wire::integer(1));
    table.rows.push_back({ wire::integer(1), wire::integer(2) });
    EXPECT_EQ(rejected(requestWith({ table })).code(), StatusCode::InvalidArgument);
}

TEST(RequestMapperTest, DuplicateColumnAlreadyExists)
{
    EngineTable table;
    table.name = "t";
    table.columns = { wire::column("c", EngineDataType::Integer), wire::column("c", EngineDataType::String) };
    EXPECT_EQ(rejected(requestWith({ table })).code(), StatusCode::AlreadyExists);
}

// A std::map would silently keep only one of the two.
TEST(RequestMapperTest, DuplicateTableAlreadyExists)
{
    Status const status = rejected(requestWith({ wire::table(fixtures::usersTable()), wire::table(fixtures::usersTable()) }));
    EXPECT_EQ(status.code(), StatusCode::AlreadyExists);
    EXPECT_NE(status.message().find("'users'"), std::string::npos) << status.message();
}

TEST(RequestMapperTest, DuplicateMaskAlreadyExists)
{
    EngineRequest request = requestWith({ wire::table(fixtures::usersTable()) });
    request.masks = { wire::mask("users", { 1, 1, 1, 1 }), wire::mask("users", { 0, 0, 0, 0 }) };
    Status const status = rejected(request);
    EXPECT_EQ(status.code(), StatusCode::AlreadyExists);
    EXPECT_NE(status.message().find("'users'"), std::string::npos) << status.message();
}

TEST(RequestMapperTest, InputRowLimitCountsAllTables)
{
    EngineRequest const request = requestWith({ wire::table(fixtures::usersTable()), wire::table(fixtures::ordersTable()) });
    Limits limits;
    limits.maxInputRows = fixtures::kUsersRows + fixtures::kOrdersRows;
    EXPECT_TRUE(toPlan(request, limits).ok()) << "exactly at the limit is allowed";
    limits.maxInputRows -= 1;
    EXPECT_EQ(rejected(request, limits).code(), StatusCode::ResourceExhausted);
}

TEST(RequestMapperTest, InputRowLimitIsCheckedFirst)
{
    EngineRequest const request = requestWith({ wire::table(fixtures::usersTable()), wire::table(fixtures::usersTable()) });
    Limits limits;
    limits.maxInputRows = 1;
    EXPECT_EQ(rejected(request, limits).code(), StatusCode::ResourceExhausted);
}

// ---------------------------------------------------------------------------
// Results and statuses
// ---------------------------------------------------------------------------

TEST(ResultMapperTest, TableBecomesADataBatch)
{
    Table const people = fixtures::peopleTable();
    EngineResultBatch const batch = service::toBatch(people, "r9");
    EngineTable const expected = wire::table(people);

    EXPECT_EQ(batch.requestId, "r9");
    EXPECT_FALSE(batch.lastBatch);
    EXPECT_TRUE(batch.status.ok());
    ASSERT_EQ(batch.columns.size(), expected.columns.size());
    for (std::size_t i = 0; i < expected.columns.size(); ++i) {
        EXPECT_EQ(batch.columns[i].name, expected.columns[i].name);
        EXPECT_EQ(batch.columns[i].type, expected.columns[i].type);
        EXPECT_EQ(batch.columns[i].nullable, expected.columns[i].nullable);
    }
    wire::expectRows(batch.rows, expected.rows);
}

TEST(ResultMapperTest, FloatsAndBooleansKeepTheirTypes)
{
    wire::expectRows(service::toBatch(fixtures::employeesTable(), "r").rows, wire::table(fixtures::employeesTable()).rows);
    wire::expectRows(service::toBatch(fixtures::usersTable(), "r").rows, wire::table(fixtures::usersTable()).rows);
}

TEST(ResultMapperTest, EveryStatusCodeKeepsItsNameAndMessage)
{
    std::vector<std::pair<Status, EngineStatusCode>> const cases {
        { Status {}, EngineStatusCode::Ok },
        { Status::invalidArgument("m"), EngineStatusCode::InvalidArgument },
        { Status::notFound("m"), EngineStatusCode::NotFound },
        { Status::alreadyExists("m"), EngineStatusCode::AlreadyExists },
        { Status::typeMismatch("m"), EngineStatusCode::TypeMismatch },
        { Status::resourceExhausted("m"), EngineStatusCode::ResourceExhausted },
        { Status::deadlineExceeded("m"), EngineStatusCode::DeadlineExceeded },
        { Status::internal("m"), EngineStatusCode::Internal },
    };
    for (auto const& [status, code] : cases) {
        EngineStatus const mapped = service::toEngineStatus(status);
        EXPECT_EQ(mapped.code, code);
        EXPECT_EQ(mapped.message, status.message());
    }
}
