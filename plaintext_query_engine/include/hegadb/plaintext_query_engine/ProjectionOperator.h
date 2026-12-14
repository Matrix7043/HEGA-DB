#ifndef PLAINTEXT_QUERY_ENGINE_PROJECTION_OPERATOR_H
#define PLAINTEXT_QUERY_ENGINE_PROJECTION_OPERATOR_H

#include "hegadb/plaintext_query_engine/Operator.h"
#include <memory>
#include <vector>
namespace hegadb::plaintext {

class ProjectionOperator : public Operator {
public:
    ProjectionOperator(std::unique_ptr<Operator> child, std::vector<std::string> columns);

private:
    std::unique_ptr<Operator> child_;
    std::vector<std::string> columns_;
};

}

#endif // !PLAINTEXT_QUERY_ENGINE_PROJECTION_OPERATOR_H
