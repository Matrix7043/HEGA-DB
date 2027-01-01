#include "hegadb/plaintext_query_engine/Plan.h"
#include <hegadb/plaintext_query_engine/Expr.h>
#include <hegadb/plaintext_query_engine/FilterOperator.h>
#include <hegadb/plaintext_query_engine/HashJoinOperator.h>
#include <hegadb/plaintext_query_engine/Mask.h>
#include <hegadb/plaintext_query_engine/PlanBuilder.h>
#include <hegadb/plaintext_query_engine/ProjectionOperator.h>
#include <hegadb/plaintext_query_engine/ScanOperator.h>
#include <hegadb/plaintext_query_engine/StatusMacros.h>
#include <hegadb/plaintext_query_engine/Table.h>

#include <cassert>
#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace hegadb::plaintext {

namespace {

std::string stripBeforeDot(std::string const& s)
{
    auto pos = s.rfind('.');
    if (pos == std::string::npos) {
        return s; // no dot found, return as-is
    }
    return s.substr(pos + 1);
}

std::vector<std::string> projectionColumns(Plan const& plan, bool joinBool = false)
{
    if (plan.projection.empty())
        return { "*" };
    if (!joinBool) {
        std::vector<std::string> cols;
        for (auto const& col : plan.projection) {
            cols.push_back(stripBeforeDot(col));
        }
        return cols;
    }
    return plan.projection;
}

std::unique_ptr<FilterOperator> createScanAndFilter(Table const& table, std::size_t batchSize, Mask const& mask, ExecutionContext const& context)
{
    auto scanOp = std::make_unique<ScanOperator>(table, batchSize, context);
    return std::make_unique<FilterOperator>(std::move(scanOp), mask, context);
}

std::unique_ptr<FilterOperator> createScanAndFilter(Table const& table, std::size_t batchSize, Expr const& expr, ExecutionContext const& context)
{
    auto scanOp = std::make_unique<ScanOperator>(table, batchSize, context);
    return std::make_unique<FilterOperator>(std::move(scanOp), clone(expr), context);
}

std::unique_ptr<Operator> createTableInput(Plan const& plan, std::string const& key, Table const& table, ExecutionContext const& context)
{
    if (auto predIt = plan.predicates.find(key); predIt != plan.predicates.end()) {
        return createScanAndFilter(table, plan.batchSize, predIt->second, context);
    }
    if (auto maskIt = plan.masks.find(key); maskIt != plan.masks.end()) {
        return createScanAndFilter(table, plan.batchSize, maskIt->second, context);
    }
    return std::make_unique<ScanOperator>(table, plan.batchSize, context);
}

std::unique_ptr<Operator> createJoinAndProjection(Plan const& plan, ExecutionContext const& context)
{
    assert(plan.tables.size() == 2 && "planBuilder: join requires exactly two tables");
    assert(plan.join.has_value() && "planBuilder: join requires a join spec");

    auto const& join = *plan.join;
    JoinInput left { createTableInput(plan, join.leftTable, plan.tables.at(join.leftTable), context), join.leftTable, join.leftColumn };
    JoinInput right { createTableInput(plan, join.rightTable, plan.tables.at(join.rightTable), context), join.rightTable, join.rightColumn };
    auto hashJoinOp = std::make_unique<HashJoinOperator>(std::move(left), std::move(right), context);

    return std::make_unique<ProjectionOperator>(std::move(hashJoinOp), projectionColumns(plan, true), context);
}

std::unique_ptr<Operator> createProjection(Plan const& plan, ExecutionContext const& context)
{
    assert(plan.tables.size() == 1 && "planBuilder: normalQuery requires exactly 1 table");

    auto const& [key, table] = *plan.tables.begin();
    auto inputOp = createTableInput(plan, key, table, context);

    return std::make_unique<ProjectionOperator>(std::move(inputOp), projectionColumns(plan), context);
}

}

Result<std::unique_ptr<Operator>> buildOperatorTree(Plan const& plan, ExecutionContext const& context)
{
    PQE_RETURN_IF_ERROR(validate(plan));
    if (plan.join.has_value()) {
        return createJoinAndProjection(plan, context);
    }
    return createProjection(plan, context);
}

}
