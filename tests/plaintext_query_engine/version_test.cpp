// Smoke tests for the plaintext query engine module skeleton (step 1).
//
// These tests prove that the build wiring works end to end:
//   - the public header is found through the library's include path,
//   - the declaration lives in namespace hegadb::plaintext,
//   - the definition in src/version.cpp is compiled and linked,
//   - GoogleTest and CTest pick the test up.

#include <hegadb/plaintext_query_engine/Version.h>

#include <gtest/gtest.h>

#include <cctype>
#include <cstddef>
#include <string_view>
#include <type_traits>

namespace {

// Compile-time checks on the declaration itself (learncpp 9.6).
// If the signature in version.h drifts from the plan, the build stops here
// instead of a test failing at run time.
static_assert(std::is_same_v<decltype(hegadb::plaintext::version()), std::string_view>,
    "version() must return std::string_view");
static_assert(noexcept(hegadb::plaintext::version()),
    "version() must be declared noexcept");

bool isAsciiDigit(char c)
{
    return std::isdigit(static_cast<unsigned char>(c)) != 0;
}

} // namespace

TEST(VersionTest, LibraryLinksAndVersionIsNotEmpty)
{
    std::string_view const v = hegadb::plaintext::version();

    EXPECT_FALSE(v.empty());
}

TEST(VersionTest, VersionIsThreeDotSeparatedNumbers)
{
    // Expected shape: MAJOR.MINOR.PATCH, for example "0.1.0".
    std::string_view const v = hegadb::plaintext::version();
    ASSERT_FALSE(v.empty());

    std::size_t dots = 0;
    bool previousWasDot = true; // a leading dot counts as an empty part

    for (char const c : v) {
        if (c == '.') {
            EXPECT_FALSE(previousWasDot) << "empty number part in \"" << v << '"';
            ++dots;
            previousWasDot = true;
        } else {
            EXPECT_TRUE(isAsciiDigit(c)) << "unexpected character '" << c << "' in \"" << v << '"';
            previousWasDot = false;
        }
    }

    EXPECT_EQ(dots, 2u) << "version \"" << v << "\" should have exactly two dots";
    EXPECT_FALSE(previousWasDot) << "version \"" << v << "\" must not end with a dot";
}

TEST(VersionTest, VersionIsStableAcrossCalls)
{
    // version() hands out a view, so the characters it points at must outlive
    // the call. Two calls must therefore see identical text.
    std::string_view const first = hegadb::plaintext::version();
    std::string_view const second = hegadb::plaintext::version();

    EXPECT_EQ(first, second);
}
