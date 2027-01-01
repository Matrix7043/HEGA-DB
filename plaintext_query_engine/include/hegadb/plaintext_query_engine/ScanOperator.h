#ifndef PLAINTEXT_QUERY_ENGINE_SCAN_OPERATOR_H
#define PLAINTEXT_QUERY_ENGINE_SCAN_OPERATOR_H

#include "hegadb/plaintext_query_engine/Batch.h"
#include "hegadb/plaintext_query_engine/ExecutionContext.h"
#include "hegadb/plaintext_query_engine/Operator.h"
#include "hegadb/plaintext_query_engine/Result.h"
#include "hegadb/plaintext_query_engine/Schema.h"
#include "hegadb/plaintext_query_engine/Status.h"
#include "hegadb/plaintext_query_engine/Table.h"

#include <cstddef>

namespace hegadb::plaintext {

class ScanOperator : public Operator {
public:
    ScanOperator(Table const& table, std::size_t batchSize, ExecutionContext const& context = { });
    ScanOperator(Table&&, std::size_t batchSize, ExecutionContext const& context = { }) = delete;
    Status open() override;
    Result<std::optional<Batch>> next() override;
    void close() override;
    Schema const& outputSchema() const override;

private:
    Table const& table_;
    std::size_t batchSize_;
    ExecutionContext context_;
    std::size_t scanOffset_ { 0 };
    bool isOpen_ { false };
};

}

#endif // !PLAINTEXT_QUERY_ENGINE_SCAN_OPERATOR_H
