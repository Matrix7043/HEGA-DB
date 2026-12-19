// Tests for the engine's cell type, Value (step 2).
//
// Value is the one type every cell in a table has. These tests pin down:
//   - the exact alternatives and their order (compile time),
//   - the engine's OWN DataType enum (independent of hegadb::types),
//   - typeOf: which DataType each alternative maps to,
//   - which literals land in which alternative (the variant's converting
//     constructor has surprising rules; see learncpp 10.4),
//   - isNumeric,
//   - numericAsDouble: the one documented int -> double conversion,
//   - toString: an exact, unambiguous text form used in test messages.

#include <hegadb/plaintext_query_engine/DataType.h>
#include <hegadb/plaintext_query_engine/Value.h>

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>

using hegadb::plaintext::DataType;
using hegadb::plaintext::isNumeric;
using hegadb::plaintext::numericAsDouble;
using hegadb::plaintext::toString;
using hegadb::plaintext::typeOf;
using hegadb::plaintext::Value;

namespace {

// ---------------------------------------------------------------------------
// Compile-time contract (learncpp 9.6, 10.7)
// ---------------------------------------------------------------------------

// Value must be a type ALIAS for exactly this variant, in exactly this order.
// The order fixes Value::index(), and other steps will rely on it.
// Step 8 added std::monostate (NULL) FIRST, so a default-constructed Value
// is NULL rather than a silent 0.
static_assert(std::is_same_v<Value, std::variant<std::monostate, std::int64_t, std::string, bool, double>>,
    "Value must be using Value = std::variant<std::monostate, std::int64_t, std::string, bool, double>");

// The engine owns its DataType: a scoped enum (learncpp 13.6) in
// hegadb::plaintext, so it never silently converts to an integer.
static_assert(std::is_enum_v<DataType>, "DataType must be an enum");
static_assert(!std::is_convertible_v<DataType, int>,
    "DataType must be an enum class (scoped), not a plain enum");

static_assert(std::is_same_v<decltype(typeOf(std::declval<Value const&>())), DataType>,
    "typeOf must return hegadb::plaintext::DataType");
static_assert(std::is_same_v<decltype(toString(std::declval<Value const&>())), std::string>,
    "toString must return std::string");
static_assert(std::is_same_v<decltype(isNumeric(std::declval<Value const&>())), bool>,
    "isNumeric must return bool");
static_assert(std::is_same_v<decltype(numericAsDouble(std::declval<Value const&>())), double>,
    "numericAsDouble must return double");

// A std::size_t does not fit in std::int64_t without narrowing, so the variant
// refuses to be built from one. The engine must convert explicitly
// (static_cast) instead of relying on an implicit conversion (learncpp 10.4).
static_assert(!std::is_constructible_v<Value, std::uint64_t>,
    "a Value must not be implicitly built from an unsigned 64-bit integer");

} // namespace

// ---------------------------------------------------------------------------
// typeOf
// ---------------------------------------------------------------------------

TEST(ValueTypeOfTest, IntegerMapsToInteger)
{
    EXPECT_EQ(typeOf(Value { std::int64_t { 42 } }), DataType::Integer);
}

TEST(ValueTypeOfTest, StringMapsToString)
{
    EXPECT_EQ(typeOf(Value { std::string { "abc" } }), DataType::String);
}

TEST(ValueTypeOfTest, BooleanMapsToBoolean)
{
    EXPECT_EQ(typeOf(Value { true }), DataType::Boolean);
    EXPECT_EQ(typeOf(Value { false }), DataType::Boolean);
}

TEST(ValueTypeOfTest, DoubleMapsToFloat)
{
    // The type is called Float; the engine stores it as double.
    EXPECT_EQ(typeOf(Value { 2.5 }), DataType::Float);
}

TEST(ValueTypeOfTest, EmptyStringIsStillAString)
{
    EXPECT_EQ(typeOf(Value { std::string {} }), DataType::String);
}

// ---------------------------------------------------------------------------
// Which alternative a literal lands in
// ---------------------------------------------------------------------------

TEST(ValueConstructionTest, PlainIntLiteralBecomesInteger)
{
    // int -> int64_t is the only non-narrowing choice; int -> double and
    // int -> bool are narrowing, so the variant does not consider them.
    EXPECT_EQ(typeOf(Value { 5 }), DataType::Integer);
}

TEST(ValueConstructionTest, StringLiteralBecomesStringNotBoolean)
{
    // Before C++20, a const char* could silently pick bool. It must not.
    EXPECT_EQ(typeOf(Value { "abc" }), DataType::String);
}

TEST(ValueConstructionTest, FloatLiteralBecomesFloat)
{
    EXPECT_EQ(typeOf(Value { 1.5f }), DataType::Float);
}

// ---------------------------------------------------------------------------
// isNumeric
// ---------------------------------------------------------------------------

TEST(ValueIsNumericTest, IntegerAndFloatAreNumeric)
{
    EXPECT_TRUE(isNumeric(Value { std::int64_t { 0 } }));
    EXPECT_TRUE(isNumeric(Value { -3.25 }));
}

TEST(ValueIsNumericTest, StringAndBooleanAreNotNumeric)
{
    EXPECT_FALSE(isNumeric(Value { std::string { "abc" } }));
    EXPECT_FALSE(isNumeric(Value { true }));
}

TEST(ValueIsNumericTest, StringThatLooksLikeANumberIsNotNumeric)
{
    // Type rule: no implicit string -> number conversion, ever.
    EXPECT_FALSE(isNumeric(Value { std::string { "42" } }));
}

// ---------------------------------------------------------------------------
// numericAsDouble: the written rule "Integer with Float: compared as double"
// ---------------------------------------------------------------------------

TEST(ValueNumericRuleTest, IntegerConvertsToSameDouble)
{
    EXPECT_EQ(numericAsDouble(Value { std::int64_t { 5 } }), 5.0);
    EXPECT_EQ(numericAsDouble(Value { std::int64_t { -12 } }), -12.0);
}

TEST(ValueNumericRuleTest, DoubleIsReturnedUnchanged)
{
    EXPECT_EQ(numericAsDouble(Value { 2.5 }), 2.5);
}

TEST(ValueNumericRuleTest, IntegerOneAndFloatOneCompareEqualAsDouble)
{
    EXPECT_EQ(numericAsDouble(Value { std::int64_t { 1 } }), numericAsDouble(Value { 1.0 }));
}

TEST(ValueNumericRuleTest, LargeIntegersLosePrecisionAsDocumented)
{
    // A double has 53 bits of precision. 2^53 + 1 cannot be represented and
    // rounds to 2^53. This is the documented caveat of the rule (learncpp
    // 10.3), not a bug. If this test fails, the conversion is not a plain
    // int64_t -> double conversion.
    constexpr std::int64_t twoPow53 = std::int64_t { 1 } << 53;

    EXPECT_EQ(numericAsDouble(Value { twoPow53 + 1 }), static_cast<double>(twoPow53));
}

#ifndef NDEBUG
TEST(ValueNumericRuleDeathTest, NonNumericValueTripsTheAssert)
{
    // Calling numericAsDouble on a non-numeric Value is a programming error.
    // In builds with asserts enabled it must stop the program (learncpp 9.6).
    EXPECT_DEATH(static_cast<void>(numericAsDouble(Value { std::string { "x" } })), "");
    EXPECT_DEATH(static_cast<void>(numericAsDouble(Value { true })), "");
}
#endif

// ---------------------------------------------------------------------------
// toString: exact formats (see guide step 2, "toString format")
// ---------------------------------------------------------------------------

TEST(ValueToStringTest, IntegerIsPlainDecimal)
{
    EXPECT_EQ(toString(Value { std::int64_t { 42 } }), "42");
    EXPECT_EQ(toString(Value { std::int64_t { -7 } }), "-7");
    EXPECT_EQ(toString(Value { std::int64_t { 0 } }), "0");
}

TEST(ValueToStringTest, IntegerExtremes)
{
    EXPECT_EQ(toString(Value { std::numeric_limits<std::int64_t>::max() }), "9223372036854775807");
    EXPECT_EQ(toString(Value { std::numeric_limits<std::int64_t>::min() }), "-9223372036854775808");
}

TEST(ValueToStringTest, StringIsWrappedInSingleQuotes)
{
    EXPECT_EQ(toString(Value { std::string { "abc" } }), "'abc'");
    EXPECT_EQ(toString(Value { std::string { "hello world" } }), "'hello world'");
}

TEST(ValueToStringTest, EmptyStringIsTwoQuotes)
{
    EXPECT_EQ(toString(Value { std::string {} }), "''");
}

TEST(ValueToStringTest, BooleanIsTrueOrFalse)
{
    EXPECT_EQ(toString(Value { true }), "true");
    EXPECT_EQ(toString(Value { false }), "false");
}

TEST(ValueToStringTest, FloatUsesShortestRoundTripForm)
{
    EXPECT_EQ(toString(Value { 2.5 }), "2.5");
    EXPECT_EQ(toString(Value { 0.1 }), "0.1");
    EXPECT_EQ(toString(Value { -3.75 }), "-3.75");
}

TEST(ValueToStringTest, WholeFloatKeepsADecimalPoint)
{
    // So that a Float never prints the same as an Integer.
    EXPECT_EQ(toString(Value { 1.0 }), "1.0");
    EXPECT_EQ(toString(Value { -0.0 }), "-0.0");
    EXPECT_EQ(toString(Value { 100.0 }), "100.0");
}

TEST(ValueToStringTest, VeryLargeOrSmallFloatUsesExponent)
{
    // Already unambiguous (it has an 'e'), so no ".0" is added.
    EXPECT_EQ(toString(Value { 1e300 }), "1e+300");
    EXPECT_EQ(toString(Value { 1e-300 }), "1e-300");
}

TEST(ValueToStringTest, SpecialFloats)
{
    EXPECT_EQ(toString(Value { std::numeric_limits<double>::infinity() }), "inf");
    EXPECT_EQ(toString(Value { -std::numeric_limits<double>::infinity() }), "-inf");
    EXPECT_EQ(toString(Value { std::numeric_limits<double>::quiet_NaN() }), "nan");
}

TEST(ValueToStringTest, EveryTypePrintsDifferently)
{
    // The whole point of toString: a test failure message must show WHICH
    // type a value had, not only its digits.
    std::string const asInteger = toString(Value { std::int64_t { 1 } });
    std::string const asFloat = toString(Value { 1.0 });
    std::string const asString = toString(Value { std::string { "1" } });
    std::string const asBoolean = toString(Value { true });

    EXPECT_NE(asInteger, asFloat);
    EXPECT_NE(asInteger, asString);
    EXPECT_NE(asFloat, asString);
    EXPECT_NE(asBoolean, asInteger);
}
