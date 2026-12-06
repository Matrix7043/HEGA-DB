#include <cstddef>
#include <hegadb/plaintext_query_engine/Version.h>
#include <string_view>

namespace hegadb::plaintext {

namespace {

constexpr std::string_view kVersion { "0.0.0" };

constexpr bool isDottedTriple(std::string_view text) noexcept
{
    if (text.empty())
        return false;

    std::size_t parts = 0;
    constexpr std::size_t expected_parts = 3;
    std::size_t pos = 0;

    while (pos <= text.size()) {
        std::size_t const dot = text.find('.', pos);
        std::string_view const segment = (dot == std::string_view::npos) ? text.substr(pos) : text.substr(pos, dot - pos);
        if (segment.empty())
            return false;
        for (char c : segment) {
            if (c < '0' || c > '9')
                return false;
        }
        ++parts;
        if (dot == std::string_view::npos)
            break;
        pos = dot + 1;
    }

    return parts == expected_parts;
}
static_assert(isDottedTriple(kVersion), "kVersion must look like MAJOR.MINOR.PATCH");

}

// Returns the current version number of plaintext_query_engine
std::string_view version() noexcept
{
    return kVersion;
}

}
