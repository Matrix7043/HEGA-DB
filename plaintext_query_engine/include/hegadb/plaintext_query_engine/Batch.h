#ifndef PLAINTEXT_QUERY_ENGINE_BATCH_H
#define PLAINTEXT_QUERY_ENGINE_BATCH_H

#include "hegadb/plaintext_query_engine/Table.h"

#include <cstddef>
#include <vector>

namespace hegadb::plaintext {

struct Batch {
    Table rows;
    std::vector<std::size_t> sourceRows;
};

}

#endif // !PLAINTEXT_QUERY_ENGINE_BATCH_H
