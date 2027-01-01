#ifndef HEGADB_TRANSPORT_ENGINE_TYPES_H
#define HEGADB_TRANSPORT_ENGINE_TYPES_H

// Plain C++ mirrors of the messages in protocol/proto/engine.proto. Callers of
// the engine transport see only these, never protobuf or gRPC.

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace hegadb::transport {

enum class EngineDataType {
    Unspecified,
    Integer,
    Float,
    String,
    Boolean
};

struct EngineColumn {
    std::string name;
    EngineDataType type { EngineDataType::Unspecified };
    bool nullable { true };
};

struct EngineValue {
    // false: the value is NULL, and data is ignored
    bool valid { false };
    std::variant<std::monostate, std::int64_t, double, std::string, bool> data;
};

using EngineRow = std::vector<EngineValue>;

struct EngineTable {
    std::string name;
    std::vector<EngineColumn> columns;
    std::vector<EngineRow> rows;
};

struct EngineMask {
    std::string table;
    std::vector<std::uint8_t> flags; // one per row, non-zero keeps the row
};

struct EngineJoin {
    std::string leftTable;
    std::string leftColumn;
    std::string rightTable;
    std::string rightColumn;
};

struct EngineRequest {
    std::string requestId;
    std::vector<EngineTable> tables;
    std::vector<EngineMask> masks;
    std::optional<EngineJoin> join;
    std::vector<std::string> projection; // empty means *

    // How long the client waits for the whole answer; in the server, the time
    // that is left. Travels as the call's deadline, not in the message.
    std::optional<std::chrono::milliseconds> timeout;
};

enum class EngineStatusCode {
    Ok,
    InvalidArgument,
    NotFound,
    AlreadyExists,
    TypeMismatch,
    ResourceExhausted,
    DeadlineExceeded,
    Internal,
    Cancelled // made by the client, never sent
};

struct EngineStatus {
    EngineStatusCode code { EngineStatusCode::Ok };
    std::string message;

    bool ok() const noexcept { return code == EngineStatusCode::Ok; }
};

struct EngineResultBatch {
    std::string requestId;
    std::vector<EngineColumn> columns;
    std::vector<EngineRow> rows;
    bool lastBatch { false };
    EngineStatus status;
};

}

#endif // !HEGADB_TRANSPORT_ENGINE_TYPES_H
