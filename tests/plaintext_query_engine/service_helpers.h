#ifndef PLAINTEXT_QUERY_ENGINE_TESTS_SERVICE_HELPERS_H
#define PLAINTEXT_QUERY_ENGINE_TESTS_SERVICE_HELPERS_H

// Helpers for the transport and service tests (plan step 10). They build
// transport structs by hand, on purpose without the service's own mapper, so
// a mistake there can't hide itself.

#include <hegadb/plaintext_query_engine/DataType.h>
#include <hegadb/plaintext_query_engine/Table.h>
#include <hegadb/plaintext_query_engine/Value.h>
#include <hegadb/transport/types/EngineTypes.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace hegadb::plaintext::wire {

inline transport::EngineColumn column(std::string name, transport::EngineDataType type, bool nullable = true)
{
    transport::EngineColumn result;
    result.name = std::move(name);
    result.type = type;
    result.nullable = nullable;
    return result;
}

inline transport::EngineValue null()
{
    return transport::EngineValue {};
}

inline transport::EngineValue integer(std::int64_t value)
{
    transport::EngineValue result;
    result.valid = true;
    result.data = value;
    return result;
}

inline transport::EngineValue real(double value)
{
    transport::EngineValue result;
    result.valid = true;
    result.data = value;
    return result;
}

inline transport::EngineValue text(std::string value)
{
    transport::EngineValue result;
    result.valid = true;
    result.data = std::move(value);
    return result;
}

inline transport::EngineValue boolean(bool value)
{
    transport::EngineValue result;
    result.valid = true;
    result.data = value;
    return result;
}

inline transport::EngineDataType typeOnWire(DataType type)
{
    switch (type) {
    case DataType::Integer:
        return transport::EngineDataType::Integer;
    case DataType::Float:
        return transport::EngineDataType::Float;
    case DataType::String:
        return transport::EngineDataType::String;
    case DataType::Boolean:
        return transport::EngineDataType::Boolean;
    case DataType::Null:
        break;
    }
    return transport::EngineDataType::Unspecified;
}

// An engine table (usually a fixture) as a client would send it.
inline transport::EngineTable table(Table const& source)
{
    transport::EngineTable result;
    result.name = source.name();
    for (std::size_t i = 0; i < source.schema().size(); ++i) {
        ColumnDef const& def = source.schema().column(i);
        result.columns.push_back(column(def.name, typeOnWire(def.type), def.nullable));
    }
    for (std::size_t r = 0; r < source.rowCount(); ++r) {
        transport::EngineRow row;
        for (Value const& value : source.row(r)) {
            if (auto const* i = std::get_if<std::int64_t>(&value)) {
                row.push_back(integer(*i));
            } else if (auto const* d = std::get_if<double>(&value)) {
                row.push_back(real(*d));
            } else if (auto const* s = std::get_if<std::string>(&value)) {
                row.push_back(text(*s));
            } else if (auto const* b = std::get_if<bool>(&value)) {
                row.push_back(boolean(*b));
            } else {
                row.push_back(null());
            }
        }
        result.rows.push_back(std::move(row));
    }
    return result;
}

inline transport::EngineMask mask(std::string tableName, std::vector<std::uint8_t> flags)
{
    transport::EngineMask result;
    result.table = std::move(tableName);
    result.flags = std::move(flags);
    return result;
}

inline transport::EngineJoin join(std::string leftTable, std::string leftColumn, std::string rightTable, std::string rightColumn)
{
    transport::EngineJoin result;
    result.leftTable = std::move(leftTable);
    result.leftColumn = std::move(leftColumn);
    result.rightTable = std::move(rightTable);
    result.rightColumn = std::move(rightColumn);
    return result;
}

// Compares values as the contract does: two NULLs are the same, whatever
// their data holds.
inline bool same(transport::EngineValue const& a, transport::EngineValue const& b)
{
    if (!a.valid || !b.valid) {
        return a.valid == b.valid;
    }
    return a.data == b.data;
}

inline void expectRows(std::vector<transport::EngineRow> const& actual, std::vector<transport::EngineRow> const& expected)
{
    ASSERT_EQ(actual.size(), expected.size());
    for (std::size_t r = 0; r < expected.size(); ++r) {
        ASSERT_EQ(actual[r].size(), expected[r].size()) << "row " << r;
        for (std::size_t c = 0; c < expected[r].size(); ++c) {
            EXPECT_TRUE(same(actual[r][c], expected[r][c])) << "row " << r << ", column " << c;
        }
    }
}

inline std::vector<std::string> names(std::vector<transport::EngineColumn> const& columns)
{
    std::vector<std::string> result;
    for (transport::EngineColumn const& c : columns) {
        result.push_back(c.name);
    }
    return result;
}

// Everything one call delivered.
struct Received {
    std::vector<transport::EngineResultBatch> batches;
    transport::EngineStatus status;

    std::vector<transport::EngineRow> rows() const
    {
        std::vector<transport::EngineRow> result;
        for (transport::EngineResultBatch const& batch : batches) {
            result.insert(result.end(), batch.rows.begin(), batch.rows.end());
        }
        return result;
    }
};

// The rules of "The stream" in docs/interface.md that hold for every
// complete stream, successful or not.
inline void expectCompleteStream(std::vector<transport::EngineResultBatch> const& batches, std::string const& requestId)
{
    ASSERT_FALSE(batches.empty()) << "even a failed query gets a closing batch";
    for (std::size_t i = 0; i < batches.size(); ++i) {
        transport::EngineResultBatch const& batch = batches[i];
        bool const closing = i + 1 == batches.size();
        EXPECT_EQ(batch.requestId, requestId) << "batch " << i;
        EXPECT_EQ(batch.lastBatch, closing) << "batch " << i;
        if (closing) {
            EXPECT_TRUE(batch.rows.empty()) << "the closing batch has no rows";
            EXPECT_EQ(batch.columns.empty(), !batch.status.ok()) << "columns on success, none on failure";
        } else {
            EXPECT_FALSE(batch.rows.empty()) << "batch " << i;
            EXPECT_FALSE(batch.columns.empty()) << "batch " << i;
            EXPECT_TRUE(batch.status.ok()) << "batch " << i;
        }
    }
}

} // namespace hegadb::plaintext::wire

#endif // PLAINTEXT_QUERY_ENGINE_TESTS_SERVICE_HELPERS_H
