#include <hegadb/plaintext_query_engine/DataType.h>
#include <hegadb/plaintext_query_engine/Evaluate.h>
#include <hegadb/plaintext_query_engine/Plan.h>
#include <hegadb/plaintext_query_engine/StatusMacros.h>

#include <format>
#include <map>
#include <sstream>
#include <string>
#include <unordered_set>

namespace hegadb::plaintext {

namespace {

Status verifyTableContents(Plan const& plan, bool joinBool = false)
{
    auto const& tables = plan.tables;

    if (!joinBool) {
        if (tables.size() != 1) {
            auto const& second = std::next(tables.begin())->second;
            return Status::invalidArgument("plan: query must have exactly 1 tables, received additional table: '" + second.name() + "'");
        }
        auto const& table = tables.begin()->second;
        auto const& key = tables.begin()->first;
        if (key != table.name())
            return Status::invalidArgument(std::format("plan: table must be under its own name, name mismatch: '{}' and '{}'", key, table.name()));
        return Status();
    }

    auto const& join = plan.join.value();

    for (auto const& [key, table] : tables) {
        if (key != table.name())
            return Status::invalidArgument(std::format("plan: table must be under its own name, name mismatch: '{}' and '{}'", key, table.name()));
    }

    for (auto const& name : { join.leftTable, join.rightTable }) {
        if (!tables.contains(name))
            return Status::notFound("plan: join table '" + name + "' not found");
    }

    if (join.leftTable == join.rightTable)
        return Status::invalidArgument("plan: expected different join tables but got 2 '" + join.leftTable + "'");

    for (auto const& [key, table] : tables) {
        if (key != join.leftTable && key != join.rightTable)
            return Status::invalidArgument("plan: table '" + key + "' is not used by the join");
    }
    return Status();
}

Result<DataType> checkJoinKeysAndTables(std::map<std::string, Table> const& tables, std::string const& table, std::string const& col)
{
    if (tables.find(table) == tables.end())
        return Status::notFound("plan: join table '" + table + "' not found");
    auto idx = tables.find(table)->second.schema().indexOf(col);
    if (!idx.has_value())
        return Status::notFound("plan: join key '" + col + "' not found");

    return tables.find(table)->second.schema().column(idx.value()).type;
}

Status verifyJoinConditions(Plan const& plan)
{
    auto const& joinSpec = plan.join.value();

    PQE_RETURN_IF_ERROR(verifyTableContents(plan, true));

    PQE_ASSIGN_OR_RETURN(auto ltype, checkJoinKeysAndTables(plan.tables, joinSpec.leftTable, joinSpec.leftColumn));
    PQE_ASSIGN_OR_RETURN(auto rtype, checkJoinKeysAndTables(plan.tables, joinSpec.rightTable, joinSpec.rightColumn));

    if (ltype != rtype || (ltype == rtype && ltype == DataType::Float))
        return Status::typeMismatch(std::format("plan: join type '{}' and '{}' not supported", toString(ltype), toString(rtype)));

    return Status();
}

Status verifyMasks(Plan const& plan)
{
    for (auto const& [table, mask] : plan.masks) {

        if (plan.tables.find(table) == plan.tables.end())
            return Status::notFound("plan: table '" + table + "' not found for mask");

        if (plan.tables.find(table)->second.rowCount() != mask.size())
            return Status::invalidArgument("plan: mask size != '" + table + "' rowCount");
    }
    return Status();
}

Status verifyPredicatesAndMasksInd(Plan const& plan)
{
    for (auto const& [table, expr] : plan.predicates) {

        if (plan.tables.find(table) == plan.tables.end())
            return Status::notFound("plan: table '" + table + "' not found for expr");
        if (plan.masks.find(table) != plan.masks.end())
            return Status::invalidArgument("table'" + table + "'has both predicate and mask");

        // creating a dummy table to check further rules using evaluate
        Table temp(table, plan.tables.find(table)->second.schema());
        auto result = evaluate(expr, temp);
        if (!result.ok())
            return result.status();
    }
    return Status();
}

std::vector<std::string> splitByDot(std::string const& input)
{
    std::vector<std::string> parts;
    std::stringstream ss(input);
    std::string token;

    while (std::getline(ss, token, '.')) {
        parts.push_back(token);
    }
    return parts;
}

Status verifyProjections(Plan const& plan, bool joinBool = false)
{
    bool hasWildcard = false;
    for (auto const& col : plan.projection) {
        if (col == "*") {
            hasWildcard = true;
            break;
        }
    }

    if (hasWildcard) {
        if (plan.projection.size() == 1) {
            return Status();
        }
        return Status::invalidArgument("plan: '*' cannot be combined with other projections");
    }

    std::unordered_set<std::string> seen;

    for (auto const& col : plan.projection) {
        if (col.find('*') != std::string::npos) {
            return Status::invalidArgument(std::format("plan: invalid wildcard in projection '{}'", col));
        }

        auto split = splitByDot(col);
        std::string tableName;
        std::string colName;

        if (split.size() == 2) {
            tableName = split.front();
            colName = split.back();

            auto it = plan.tables.find(tableName);
            if (it == plan.tables.end()) {
                return Status::notFound(std::format("plan: table '{}' not found", tableName));
            }
            if (!it->second.schema().indexOf(colName).has_value()) {
                return Status::notFound(std::format("plan: column '{}' not found in table '{}'", colName, tableName));
            }
        } else if (split.size() == 1 && !joinBool) {
            auto const& onlyTable = plan.tables.cbegin()->second;
            tableName = onlyTable.name();
            colName = split.front();

            if (!onlyTable.schema().indexOf(colName).has_value()) {
                return Status::notFound(std::format("plan: column '{}' not found in table '{}'", colName, tableName));
            }
        } else {
            return Status::invalidArgument(std::format("plan: column '{}' is not qualified right for join", col));
        }

        // Canonical key: "emp.age" matches both "age" and "emp.age"
        std::string canonical = tableName + "." + colName;
        if (!seen.insert(canonical).second) {
            return Status::alreadyExists(std::format("plan: duplicate column '{}' in projection", col));
        }
    }
    return Status();
}

}

Status validate(Plan const& plan)
{
    if (plan.batchSize < 1)
        return Status::invalidArgument("plan: batchSize needs to be atleast 1");

    if (plan.tables.empty())
        return Status::invalidArgument("plan: There must be atleast 1 table");

    if (plan.join.has_value()) {
        PQE_RETURN_IF_ERROR(verifyJoinConditions(plan));
        PQE_RETURN_IF_ERROR(verifyProjections(plan, true));
    } else {
        PQE_RETURN_IF_ERROR(verifyTableContents(plan));
        PQE_RETURN_IF_ERROR(verifyProjections(plan));
    }

    PQE_RETURN_IF_ERROR(verifyMasks(plan));
    PQE_RETURN_IF_ERROR(verifyPredicatesAndMasksInd(plan));

    return Status();
}

}
