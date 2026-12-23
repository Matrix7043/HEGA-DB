#ifndef PLAINTEXT_QUERY_ENGINE_PLAN_H
#define PLAINTEXT_QUERY_ENGINE_PLAN_H

#include "hegadb/plaintext_query_engine/Expr.h"
#include "hegadb/plaintext_query_engine/Mask.h"
#include "hegadb/plaintext_query_engine/Status.h"
#include "hegadb/plaintext_query_engine/Table.h"

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace hegadb::plaintext {

struct JoinSpec {
    std::string leftTable;
    std::string leftColumn;
    std::string rightTable;
    std::string rightColumn;
};

inline constexpr std::size_t kDefaultBatchSize { 1024 };

struct Plan {
    std::map<std::string, Table> tables;
    std::map<std::string, Mask> masks;
    std::map<std::string, Expr> predicates;
    std::optional<JoinSpec> join;
    std::vector<std::string> projection;
    std::size_t batchSize { kDefaultBatchSize };
};

Status validate(Plan const& plan);

}

#endif // !PLAINTEXT_QUERY_ENGINE_PLAN_H
