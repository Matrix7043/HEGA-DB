#ifndef PLAINTEXT_QUERY_ENGINE_SCAN_OPERATOR_H
#define PLAINTEXT_QUERY_ENGINE_SCAN_OPERATOR_H

#include "hegadb/plaintext_query_engine/Operator.h"
#include "hegadb/plaintext_query_engine/Table.h"
#include <cstddef>

namespace hegadb::plaintext {

class ScanOperator : public Operator {
public:
    ScanOperator(Table const& table, std::size_t batchSize);
    ScanOperator(Table&&, std::size_t batchSize) = delete;

private:
    Table const& table_;
    std::size_t batchSize_;
};

}

#endif // !PLAINTEXT_QUERY_ENGINE_SCAN_OPERATOR_H
