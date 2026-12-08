// Tests for Mask (step 4): a 0/1 flag per row, used by Filter.

#include <hegadb/plaintext_query_engine/Mask.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>

using hegadb::plaintext::andMasks;
using hegadb::plaintext::countSet;
using hegadb::plaintext::Mask;
using hegadb::plaintext::notMask;
using hegadb::plaintext::orMasks;

namespace {

// One byte per row on purpose. std::vector<bool> packs bits and its operator[]
// returns a proxy object, not a bool& (learncpp 16.12).
static_assert(std::is_same_v<Mask, std::vector<std::uint8_t>>, "Mask must be std::vector<std::uint8_t>");

static_assert(std::is_same_v<decltype(countSet(std::declval<Mask const&>())), std::size_t>,
    "countSet must return std::size_t");
static_assert(std::is_same_v<decltype(andMasks(std::declval<Mask const&>(), std::declval<Mask const&>())), Mask>,
    "andMasks must return a new Mask");

} // namespace

TEST(MaskTest, CountSetCountsOnes)
{
    EXPECT_EQ(countSet(Mask {}), 0u);
    EXPECT_EQ(countSet(Mask { 0, 0, 0 }), 0u);
    EXPECT_EQ(countSet(Mask { 1, 0, 1, 1 }), 3u);
}

TEST(MaskTest, AndMasksIsRowWiseAnd)
{
    EXPECT_EQ(andMasks(Mask { 0, 0, 1, 1 }, Mask { 0, 1, 0, 1 }), (Mask { 0, 0, 0, 1 }));
}

TEST(MaskTest, OrMasksIsRowWiseOr)
{
    EXPECT_EQ(orMasks(Mask { 0, 0, 1, 1 }, Mask { 0, 1, 0, 1 }), (Mask { 0, 1, 1, 1 }));
}

TEST(MaskTest, NotMaskFlipsEveryRow)
{
    EXPECT_EQ(notMask(Mask { 0, 1, 1, 0 }), (Mask { 1, 0, 0, 1 }));
}

TEST(MaskTest, EmptyMasksGiveEmptyResults)
{
    EXPECT_TRUE(andMasks(Mask {}, Mask {}).empty());
    EXPECT_TRUE(orMasks(Mask {}, Mask {}).empty());
    EXPECT_TRUE(notMask(Mask {}).empty());
}

TEST(MaskTest, InputsAreNotModified)
{
    Mask const a { 1, 0 };
    Mask const b { 1, 1 };

    static_cast<void>(andMasks(a, b));
    static_cast<void>(notMask(a));

    EXPECT_EQ(a, (Mask { 1, 0 }));
    EXPECT_EQ(b, (Mask { 1, 1 }));
}

TEST(MaskTest, AnyNonZeroByteCountsAsSet)
{
    // Masks decrypted from the server are not guaranteed to be exactly 0/1.
    // Every helper treats a non-zero byte as "set", and outputs only 0 or 1.
    Mask const loose { 0, 2, 255, 1 };

    EXPECT_EQ(countSet(loose), 3u);
    EXPECT_EQ(notMask(loose), (Mask { 1, 0, 0, 0 }));
    EXPECT_EQ(andMasks(loose, Mask { 7, 7, 7, 0 }), (Mask { 0, 1, 1, 0 }));
    EXPECT_EQ(orMasks(loose, Mask { 9, 0, 0, 0 }), (Mask { 1, 1, 1, 1 }));
}

TEST(MaskTest, DeMorganHolds)
{
    // not(a and b) == (not a) or (not b), for every combination of bits.
    Mask const a { 0, 0, 1, 1 };
    Mask const b { 0, 1, 0, 1 };

    EXPECT_EQ(notMask(andMasks(a, b)), orMasks(notMask(a), notMask(b)));
    EXPECT_EQ(notMask(orMasks(a, b)), andMasks(notMask(a), notMask(b)));
}

#ifndef NDEBUG
TEST(MaskDeathTest, DifferentLengthsTripTheAssert)
{
    EXPECT_DEATH(static_cast<void>(andMasks(Mask { 1, 0 }, Mask { 1 })), "");
    EXPECT_DEATH(static_cast<void>(orMasks(Mask { 1 }, Mask { 1, 0 })), "");
}
#endif
