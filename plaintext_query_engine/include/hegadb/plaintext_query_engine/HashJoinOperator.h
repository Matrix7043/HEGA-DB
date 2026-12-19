#ifndef PLAINTEXT_QUERY_ENGINE_HASH_JOIN_OPERATOR_H
#define PLAINTEXT_QUERY_ENGINE_HASH_JOIN_OPERATOR_H

#include "hegadb/plaintext_query_engine/Batch.h"
#include "hegadb/plaintext_query_engine/Operator.h"
#include "hegadb/plaintext_query_engine/Result.h"
#include "hegadb/plaintext_query_engine/Schema.h"
#include "hegadb/plaintext_query_engine/Status.h"
#include "hegadb/plaintext_query_engine/Table.h"
#include "hegadb/plaintext_query_engine/Value.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace hegadb::plaintext {

struct JoinInput {
    std::unique_ptr<Operator> child;
    std::string table;
    std::string key;
};

class HashJoinOperator : public Operator {
public:
    HashJoinOperator(JoinInput build, JoinInput probe);

    Status open() override;
    Result<std::optional<Batch>> next() override;
    Schema const& outputSchema() const override;
    void close() override;

private:
    Status prepare();
    Status buildSchema();
    Status buildHashTable();

    JoinInput build_;
    JoinInput probe_;
    Schema schema_ { };
    std::size_t joinRowsOffset_ { 0 };
    Table buildTable_ { Table("join", Schema()) };
    std::unordered_map<Value, std::vector<std::size_t>> hashTable_ { };
    bool isOpen_ { false };
};

}

#endif // !PLAINTEXT_QUERY_ENGINE_HASH_JOIN_OPERATOR_H
