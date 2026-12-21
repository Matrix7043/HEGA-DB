#ifndef PLAINTEXT_QUERY_ENGINE_DATATYPE_H
#define PLAINTEXT_QUERY_ENGINE_DATATYPE_H

#include <string>

namespace hegadb::plaintext {

enum class DataType {
    Integer,
    Float,
    String,
    Boolean,
    Null,
};

inline std::string toString(DataType type)
{
    switch (type) {
    case DataType::Integer:
        return "Integer";
    case DataType::Float:
        return "Float";
    case DataType::String:
        return "String";
    case DataType::Boolean:
        return "Boolean";
    case DataType::Null:
        return "NULL";
    }
    return "Unknown";
}

}

#endif // !PLAINTEXT_QUERY_ENGINE_DATATYPE_H
