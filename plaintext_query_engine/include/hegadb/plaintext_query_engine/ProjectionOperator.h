#ifndef PLAINTEXT_QUERY_ENGINE_PROJECTION_OPERATOR_H
#define PLAINTEXT_QUERY_ENGINE_PROJECTION_OPERATOR_H

#include "hegadb/plaintext_query_engine/Batch.h"
#include "hegadb/plaintext_query_engine/ExecutionContext.h"
#include "hegadb/plaintext_query_engine/Operator.h"
#include "hegadb/plaintext_query_engine/Result.h"
#include "hegadb/plaintext_query_engine/Schema.h"
#include "hegadb/plaintext_query_engine/Status.h"

#include <memory>
#include <vector>
namespace hegadb::plaintext {

class ProjectionOperator : public Operator {
public:
    ProjectionOperator(std::unique_ptr<Operator> child, std::vector<std::string> columns, ExecutionContext const& context = { });
    Status open() override;
    Result<std::optional<Batch>> next() override;
    void close() override;
    Schema const& outputSchema() const override;

private:
    Status resolveColumns();
    std::unique_ptr<Operator> child_;
    std::vector<std::string> columns_;
    ExecutionContext context_;
    Schema schema_ { };
    bool isOpen_ { false };
    bool isWildcard_ { false };
};

}

#endif // !PLAINTEXT_QUERY_ENGINE_PROJECTION_OPERATOR_H
