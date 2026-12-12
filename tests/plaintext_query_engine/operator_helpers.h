#ifndef PLAINTEXT_QUERY_ENGINE_TESTS_OPERATOR_HELPERS_H
#define PLAINTEXT_QUERY_ENGINE_TESTS_OPERATOR_HELPERS_H

// Shared helpers for the operator tests (step 6, provided by Claude).
//
//   drain(op)          open, call next() until the end, close; returns the batches
//   batchSizes(...)    rows per batch, e.g. {4, 4, 2}
//   sourceRowsOf(...)  every batch's sourceRows, concatenated
//   columnValues(...)  one column of a Table, as a vector
//   FakeOperator       a hand-written Operator that returns batches you give
//                      it and counts the calls made to it (learncpp 25.7: any
//                      class that overrides every pure virtual function can be
//                      used wherever an Operator is expected)

#include <hegadb/plaintext_query_engine/Batch.h>
#include <hegadb/plaintext_query_engine/Column.h>
#include <hegadb/plaintext_query_engine/Operator.h>
#include <hegadb/plaintext_query_engine/Result.h>
#include <hegadb/plaintext_query_engine/Schema.h>
#include <hegadb/plaintext_query_engine/Status.h>
#include <hegadb/plaintext_query_engine/Table.h>
#include <hegadb/plaintext_query_engine/Value.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace hegadb::plaintext::test_support {

// More next() calls than this means the operator never reports the end.
inline constexpr std::size_t kMaxBatches = 10'000;

inline std::vector<Batch> drain(Operator& op)
{
    std::vector<Batch> batches;

    Status const opened = op.open();
    if (!opened.ok()) {
        ADD_FAILURE() << "open() failed: " << opened.message();
        op.close();
        return batches;
    }

    for (std::size_t calls = 0;; ++calls) {
        if (calls == kMaxBatches) {
            ADD_FAILURE() << "next() never returned an empty optional (end of data)";
            break;
        }
        Result<std::optional<Batch>> result = op.next();
        if (!result.ok()) {
            ADD_FAILURE() << "next() failed: " << result.status().message();
            break;
        }
        if (!result.value().has_value()) {
            break;
        }
        batches.push_back(std::move(*result.value()));
    }

    op.close();
    return batches;
}

inline std::vector<std::size_t> batchSizes(std::vector<Batch> const& batches)
{
    std::vector<std::size_t> sizes;
    for (Batch const& batch : batches) {
        sizes.push_back(batch.rows.rowCount());
    }
    return sizes;
}

inline std::vector<std::size_t> sourceRowsOf(std::vector<Batch> const& batches)
{
    std::vector<std::size_t> rows;
    for (Batch const& batch : batches) {
        rows.insert(rows.end(), batch.sourceRows.begin(), batch.sourceRows.end());
    }
    return rows;
}

inline std::vector<Value> columnValues(Table const& table, std::string const& name)
{
    Result<Column const*> const column = table.column(name);
    if (!column.ok()) {
        ADD_FAILURE() << "no column '" << name << "' in table '" << table.name() << "'";
        return {};
    }
    return column.value()->values();
}

// The values of one column across all batches, in order.
inline std::vector<Value> columnValues(std::vector<Batch> const& batches, std::string const& name)
{
    std::vector<Value> values;
    for (Batch const& batch : batches) {
        std::vector<Value> const part = columnValues(batch.rows, name);
        values.insert(values.end(), part.begin(), part.end());
    }
    return values;
}

// Integers as Values, so expectations read like the fixture tables:
//   EXPECT_EQ(columnValues(t, "id"), ints({2, 3, 6, 10}));
inline std::vector<Value> ints(std::vector<std::int64_t> const& numbers)
{
    std::vector<Value> values;
    for (std::int64_t n : numbers) {
        values.emplace_back(n);
    }
    return values;
}

// ---------------------------------------------------------------------------
// FakeOperator: returns the batches it was given, one per next() call, and
// records how it was used. Set failOpen / failNextAt to make it fail.
//
// To watch a fake after handing it to a parent operator, keep a plain
// pointer to it first (the parent owns it; the pointer only observes):
//
//     auto fake = std::make_unique<FakeOperator>(schema, batches);
//     FakeOperator* spy = fake.get();
//     FilterOperator filter { std::move(fake), predicate };
//     ... spy->closes ...
// ---------------------------------------------------------------------------

class FakeOperator final : public Operator {
public:
    FakeOperator(Schema schema, std::vector<Batch> batches)
        : schema_(std::move(schema))
        , batches_(std::move(batches))
    {
    }

    Status open() override
    {
        ++opens;
        position_ = 0;
        if (failOpen) {
            return Status::internal("fake open failure");
        }
        return Status {};
    }

    Result<std::optional<Batch>> next() override
    {
        ++nexts;
        if (failNextAt.has_value() && *failNextAt == position_) {
            return Status::internal("fake next failure");
        }
        if (position_ >= batches_.size()) {
            return std::optional<Batch> {};
        }
        return std::optional<Batch> { batches_[position_++] };
    }

    void close() override
    {
        ++closes;
    }

    Schema const& outputSchema() const override
    {
        return schema_;
    }

    int opens { 0 };
    int nexts { 0 };
    int closes { 0 };
    bool failOpen { false };
    std::optional<std::size_t> failNextAt { };

private:
    Schema schema_;
    std::vector<Batch> batches_;
    std::size_t position_ { 0 };
};

} // namespace hegadb::plaintext::test_support

#endif // PLAINTEXT_QUERY_ENGINE_TESTS_OPERATOR_HELPERS_H
