#include "hegadb/transport/grpc/EngineProtoConversion.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <variant>

namespace hegadb::transport::grpc {

namespace {

namespace wire = protocol::engine;

// ---------------------------------------------------------------------------
// Enums: a switch each way, because the numbers differ
// ---------------------------------------------------------------------------

protocol::DataType toProtoType(EngineDataType type)
{
    switch (type) {
    case EngineDataType::Integer:
        return protocol::DATA_TYPE_INTEGER;
    case EngineDataType::Float:
        return protocol::DATA_TYPE_FLOAT;
    case EngineDataType::String:
        return protocol::DATA_TYPE_STRING;
    case EngineDataType::Boolean:
        return protocol::DATA_TYPE_BOOLEAN;
    case EngineDataType::Unspecified:
        break;
    }
    return protocol::DATA_TYPE_UNSPECIFIED;
}

EngineDataType fromProtoType(protocol::DataType type)
{
    switch (type) {
    case protocol::DATA_TYPE_INTEGER:
        return EngineDataType::Integer;
    case protocol::DATA_TYPE_FLOAT:
        return EngineDataType::Float;
    case protocol::DATA_TYPE_STRING:
        return EngineDataType::String;
    case protocol::DATA_TYPE_BOOLEAN:
        return EngineDataType::Boolean;
    default: // unspecified, or a number from a newer client
        return EngineDataType::Unspecified;
    }
}

wire::EngineStatusCode toProtoCode(EngineStatusCode code)
{
    switch (code) {
    case EngineStatusCode::Ok:
        return wire::ENGINE_STATUS_OK;
    case EngineStatusCode::InvalidArgument:
        return wire::ENGINE_STATUS_INVALID_ARGUMENT;
    case EngineStatusCode::NotFound:
        return wire::ENGINE_STATUS_NOT_FOUND;
    case EngineStatusCode::AlreadyExists:
        return wire::ENGINE_STATUS_ALREADY_EXISTS;
    case EngineStatusCode::TypeMismatch:
        return wire::ENGINE_STATUS_TYPE_MISMATCH;
    case EngineStatusCode::ResourceExhausted:
        return wire::ENGINE_STATUS_RESOURCE_EXHAUSTED;
    case EngineStatusCode::DeadlineExceeded:
        return wire::ENGINE_STATUS_DEADLINE_EXCEEDED;
    case EngineStatusCode::Internal:
        return wire::ENGINE_STATUS_INTERNAL;
    case EngineStatusCode::Cancelled: // client side only, has no wire code
        break;
    }
    return wire::ENGINE_STATUS_UNSPECIFIED;
}

EngineStatusCode fromProtoCode(wire::EngineStatusCode code)
{
    switch (code) {
    case wire::ENGINE_STATUS_OK:
        return EngineStatusCode::Ok;
    case wire::ENGINE_STATUS_INVALID_ARGUMENT:
        return EngineStatusCode::InvalidArgument;
    case wire::ENGINE_STATUS_NOT_FOUND:
        return EngineStatusCode::NotFound;
    case wire::ENGINE_STATUS_ALREADY_EXISTS:
        return EngineStatusCode::AlreadyExists;
    case wire::ENGINE_STATUS_TYPE_MISMATCH:
        return EngineStatusCode::TypeMismatch;
    case wire::ENGINE_STATUS_RESOURCE_EXHAUSTED:
        return EngineStatusCode::ResourceExhausted;
    case wire::ENGINE_STATUS_DEADLINE_EXCEEDED:
        return EngineStatusCode::DeadlineExceeded;
    default: // internal, missing or unknown: never report those as Ok
        return EngineStatusCode::Internal;
    }
}

// ---------------------------------------------------------------------------
// Columns and rows, shared by requests and results
// ---------------------------------------------------------------------------

void toProtoColumn(EngineColumn const& source, wire::EngineColumn* destination)
{
    destination->set_name(source.name);
    destination->set_type(toProtoType(source.type));
    destination->set_nullable(source.nullable);
}

EngineColumn fromProtoColumn(wire::EngineColumn const& source)
{
    EngineColumn result;
    result.name = source.name();
    result.type = fromProtoType(source.type());
    result.nullable = source.nullable();
    return result;
}

void toProtoValue(EngineValue const& source, wire::EngineValue* destination)
{
    destination->set_valid(source.valid);
    if (!source.valid) {
        return; // NULL: don't send data nobody may read
    }

    if (auto const* integer = std::get_if<std::int64_t>(&source.data)) {
        destination->set_integer_value(*integer);
    } else if (auto const* real = std::get_if<double>(&source.data)) {
        destination->set_float_value(*real);
    } else if (auto const* text = std::get_if<std::string>(&source.data)) {
        destination->set_string_value(*text);
    } else if (auto const* boolean = std::get_if<bool>(&source.data)) {
        destination->set_boolean_value(*boolean);
    }
}

EngineValue fromProtoValue(wire::EngineValue const& source)
{
    EngineValue result;
    result.valid = source.valid();
    if (!result.valid) {
        return result;
    }

    // Ask which member is set. A value of 0, "" or false is a real value.
    switch (source.data_case()) {
    case wire::EngineValue::kIntegerValue:
        result.data = std::int64_t { source.integer_value() };
        break;
    case wire::EngineValue::kFloatValue:
        result.data = source.float_value();
        break;
    case wire::EngineValue::kStringValue:
        result.data = std::string(source.string_value());
        break;
    case wire::EngineValue::kBooleanValue:
        result.data = source.boolean_value();
        break;
    case wire::EngineValue::DATA_NOT_SET:
        break;
    }
    return result;
}

void toProtoRow(EngineRow const& source, wire::EngineRow* destination)
{
    for (EngineValue const& value : source) {
        toProtoValue(value, destination->add_values());
    }
}

EngineRow fromProtoRow(wire::EngineRow const& source)
{
    EngineRow result;
    result.reserve(static_cast<std::size_t>(source.values_size()));
    for (auto const& value : source.values()) {
        result.push_back(fromProtoValue(value));
    }
    return result;
}

// ---------------------------------------------------------------------------
// Parts of a request
// ---------------------------------------------------------------------------

void toProtoTable(EngineTable const& source, wire::EngineTable* destination)
{
    destination->set_name(source.name);
    for (EngineColumn const& column : source.columns) {
        toProtoColumn(column, destination->add_columns());
    }
    for (EngineRow const& row : source.rows) {
        toProtoRow(row, destination->add_rows());
    }
}

EngineTable fromProtoTable(wire::EngineTable const& source)
{
    EngineTable result;
    result.name = source.name();
    for (auto const& column : source.columns()) {
        result.columns.push_back(fromProtoColumn(column));
    }
    result.rows.reserve(static_cast<std::size_t>(source.rows_size()));
    for (auto const& row : source.rows()) {
        result.rows.push_back(fromProtoRow(row));
    }
    return result;
}

void toProtoMask(EngineMask const& source, wire::EngineMask* destination)
{
    destination->set_table(source.table);
    destination->set_flags(std::string(source.flags.begin(), source.flags.end()));
}

EngineMask fromProtoMask(wire::EngineMask const& source)
{
    std::string const flags(source.flags());

    EngineMask result;
    result.table = source.table();
    result.flags.assign(flags.begin(), flags.end());
    return result;
}

void toProtoJoin(EngineJoin const& source, wire::EngineJoin* destination)
{
    destination->set_left_table(source.leftTable);
    destination->set_left_column(source.leftColumn);
    destination->set_right_table(source.rightTable);
    destination->set_right_column(source.rightColumn);
}

EngineJoin fromProtoJoin(wire::EngineJoin const& source)
{
    EngineJoin result;
    result.leftTable = source.left_table();
    result.leftColumn = source.left_column();
    result.rightTable = source.right_table();
    result.rightColumn = source.right_column();
    return result;
}

}

void toProto(EngineRequest const& source, wire::EngineRequest* destination)
{
    destination->mutable_request_id()->set_value(source.requestId);
    for (EngineTable const& table : source.tables) {
        toProtoTable(table, destination->add_tables());
    }
    for (EngineMask const& mask : source.masks) {
        toProtoMask(mask, destination->add_masks());
    }
    if (source.join.has_value()) {
        toProtoJoin(source.join.value(), destination->mutable_join());
    }
    for (std::string const& name : source.projection) {
        destination->add_projection(name);
    }
}

EngineRequest fromProto(wire::EngineRequest const& source)
{
    EngineRequest result;
    result.requestId = source.request_id().value();
    for (auto const& table : source.tables()) {
        result.tables.push_back(fromProtoTable(table));
    }
    for (auto const& mask : source.masks()) {
        result.masks.push_back(fromProtoMask(mask));
    }
    if (source.has_join()) {
        result.join = fromProtoJoin(source.join());
    }
    for (auto const& name : source.projection()) {
        result.projection.emplace_back(name);
    }
    return result;
}

void toProto(EngineResultBatch const& source, wire::EngineResultBatch* destination)
{
    destination->mutable_request_id()->set_value(source.requestId);
    for (EngineColumn const& column : source.columns) {
        toProtoColumn(column, destination->add_columns());
    }
    for (EngineRow const& row : source.rows) {
        toProtoRow(row, destination->add_rows());
    }
    destination->set_last_batch(source.lastBatch);
    destination->mutable_status()->set_code(toProtoCode(source.status.code));
    destination->mutable_status()->set_message(source.status.message);
}

EngineResultBatch fromProto(wire::EngineResultBatch const& source)
{
    EngineResultBatch result;
    result.requestId = source.request_id().value();
    for (auto const& column : source.columns()) {
        result.columns.push_back(fromProtoColumn(column));
    }
    result.rows.reserve(static_cast<std::size_t>(source.rows_size()));
    for (auto const& row : source.rows()) {
        result.rows.push_back(fromProtoRow(row));
    }
    result.lastBatch = source.last_batch();
    result.status.code = fromProtoCode(source.status().code());
    result.status.message = source.status().message();
    return result;
}

}
