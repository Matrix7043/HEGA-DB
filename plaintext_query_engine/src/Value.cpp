#include "hegadb/plaintext_query_engine/Value.h"
#include "hegadb/plaintext_query_engine/DataType.h"

#include <array>
#include <cassert>
#include <charconv>
#include <cmath>
#include <string>
#include <system_error>
#include <type_traits>
#include <variant>

namespace hegadb::plaintext {

namespace {

// Always false, but only known once T is chosen. Lets a static_assert fire
// only in the branch the compiler actually instantiates.
template<typename T>
inline constexpr bool alwaysFalse = false;

std::string formatFloat(double number)
{
    if (std::isnan(number))
        return "nan";

    std::array<char, 64> buffer { };

    auto const [end, error] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), number);
    assert(error == std::errc { } && "64 chars always fit the shortest form of a double");
    std::string text(buffer.data(), end);
    if (text.find_first_of(".en") == std::string::npos) {
        text += ".0";
    }
    return text;
}

}

DataType typeOf(Value const& value) noexcept
{
    return std::visit([](auto const& cell) -> DataType {
        using T = std::decay_t<decltype(cell)>;
        if constexpr (std::is_same_v<T, std::int64_t>) {
            return DataType::Integer;
        } else if constexpr (std::is_same_v<T, std::string>) {
            return DataType::String;
        } else if constexpr (std::is_same_v<T, bool>) {
            return DataType::Boolean;
        } else if constexpr (std::is_same_v<T, double>) {
            return DataType::Float;
        } else if constexpr (std::is_same_v<T, std::monostate>) {
            return DataType::Null;
        } else {
            static_assert(alwaysFalse<T>, "typeOf: a Value alternative is not handled");
        }
    },
        value);
}

bool isNumeric(Value const& value) noexcept
{
    return std::holds_alternative<std::int64_t>(value)
        || std::holds_alternative<double>(value);
}

double numericAsDouble(Value const& value) noexcept
{
    assert(isNumeric(value) && "numericAsDouble needs an Integer or Float");

    if (std::holds_alternative<std::int64_t>(value)) {
        auto v = std::get<std::int64_t>(value);
        return static_cast<double>(v);
    }

    return std::get<double>(value);
}

bool isNull(Value const& value) noexcept
{
    return typeOf(value) == DataType::Null;
}

std::string toString(Value const& value)
{
    return std::visit([](auto const& cell) -> std::string {
        using T = std::decay_t<decltype(cell)>;
        if constexpr (std::is_same_v<T, std::int64_t>) {
            return std::to_string(cell);
        } else if constexpr (std::is_same_v<T, std::string>) {
            return "'" + cell + "'";
        } else if constexpr (std::is_same_v<T, bool>) {
            return cell ? "true" : "false";
        } else if constexpr (std::is_same_v<T, double>) {
            return formatFloat(cell);
        } else if constexpr (std::is_same_v<T, std::monostate>) {
            return "NULL";
        } else {
            static_assert(alwaysFalse<T>, "toString: a Value alternative is not handled");
        }
    },
        value);
}

}
