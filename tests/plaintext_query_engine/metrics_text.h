#ifndef PLAINTEXT_QUERY_ENGINE_TESTS_METRICS_TEXT_H
#define PLAINTEXT_QUERY_ENGINE_TESTS_METRICS_TEXT_H

// Reads Prometheus text (plan step 13). Strict, so a line Prometheus would
// reject fails the test here. Labels must be written without spaces.

#include <gtest/gtest.h>

#include <map>
#include <regex>
#include <sstream>
#include <string>

namespace hegadb::plaintext::testing_support {

struct MetricsText {
    std::map<std::string, std::string> types; // metric -> counter, gauge, histogram
    std::map<std::string, std::string> help;  // metric -> description
    std::map<std::string, double> samples;    // series, labels included -> value

    // The value of a series; fails the test when it is missing.
    double at(std::string const& series) const
    {
        auto const found = samples.find(series);
        if (found == samples.end()) {
            ADD_FAILURE() << "no series " << series;
            return -1;
        }
        return found->second;
    }

    double errors(std::string const& code) const
    {
        return at("hegadb_engine_errors_total{code=\"" + code + "\"}");
    }

    double bucket(std::string const& upTo) const
    {
        return at("hegadb_engine_query_duration_seconds_bucket{le=\"" + upTo + "\"}");
    }
};

inline MetricsText parseMetrics(std::string const& text)
{
    static std::regex const comment(R"(# (HELP|TYPE) ([a-z_]+) (.+))");
    static std::regex const sample(R"(([a-z_]+(?:\{[a-z]+="[^" ]*"\})?) ([0-9]+(?:\.[0-9]+)?))");

    MetricsText result;
    EXPECT_FALSE(text.empty());
    EXPECT_TRUE(text.empty() || text.back() == '\n') << "the last line must end with a line break too";

    std::istringstream input(text);
    for (std::string line; std::getline(input, line);) {
        std::smatch match;
        if (std::regex_match(line, match, comment)) {
            auto& target = match[1] == "TYPE" ? result.types : result.help;
            EXPECT_TRUE(target.emplace(match[2], match[3]).second) << "twice: " << line;
        } else if (std::regex_match(line, match, sample)) {
            EXPECT_TRUE(result.samples.emplace(match[1], std::stod(match[2])).second) << "twice: " << line;
        } else {
            ADD_FAILURE() << "not Prometheus text: '" << line << "'";
        }
    }
    return result;
}

} // namespace hegadb::plaintext::testing_support

#endif // PLAINTEXT_QUERY_ENGINE_TESTS_METRICS_TEXT_H
