#ifndef PLAINTEXT_QUERY_ENGINE_VALUE_H
#define PLAINTEXT_QUERY_ENGINE_VALUE_H

#include "hegadb/plaintext_query_engine/DataType.h"

#include <cstdint>
#include <string>
#include <variant>

namespace hegadb::plaintext {

using Value = std::variant<std::monostate, std::int64_t, std::string, bool, double>;

// DataType the alternative 'value' currently holds
DataType typeOf(Value const& value) noexcept;

// Caution: Use this function for test messages only, never logs
std::string toString(Value const& value);

bool isNumeric(Value const& value) noexcept;

// The value as a double, for mixed Integer/Float comparison.
// Precondition: isNumeric(value). Asserted in debug builds; terminates in release builds.
// Caveat: integer beyond 2^53 lose precision (see docs/interface.md)
double numericAsDouble(Value const& value) noexcept;

bool isNull(Value const& value) noexcept;

}

#endif // !PLAINTEXT_QUERY_ENGINE_VALUE_H
