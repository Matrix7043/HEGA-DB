#ifndef HEGADB_TEST_RESULT_FORMATTER_H
#define HEGADB_TEST_RESULT_FORMATTER_H

#include "ResultDecryptor.h"

#include <iostream>
#include <string>
#include <vector>

namespace hegadb::test {

/**
 * @brief Display format for results
 */
enum class DisplayFormat {
    Table,      // ASCII table with borders
    CSV,        // Comma-separated values
    JSON,       // JSON array of objects
    Compact     // Space-separated, no borders
};

/**
 * @brief Configuration for result display
 */
struct FormatConfig {
    DisplayFormat format = DisplayFormat::Table;
    size_t max_column_width = 50;
    bool show_row_count = true;
    bool show_execution_time = false;
    bool color_enabled = true;
};

/**
 * @brief Pretty-prints decrypted query results in various formats
 */
class ResultFormatter {
public:
    explicit ResultFormatter(FormatConfig config = FormatConfig{});

    void format(
        DecryptedResult const& result,
        std::ostream& out = std::cout
    );

    void setFormat(DisplayFormat format);
    FormatConfig const& getConfig() const;

private:
    void formatTable(
        std::vector<std::string> const& column_names,
        std::vector<std::vector<std::string>> const& rows,
        std::ostream& out
    );

    void formatCSV(
        std::vector<std::string> const& column_names,
        std::vector<std::vector<std::string>> const& rows,
        std::ostream& out
    );

    void formatJSON(
        std::vector<std::string> const& column_names,
        std::vector<std::vector<std::string>> const& rows,
        std::ostream& out
    );

    void formatCompact(
        std::vector<std::string> const& column_names,
        std::vector<std::vector<std::string>> const& rows,
        std::ostream& out
    );

    std::vector<size_t> calculateColumnWidths(
        std::vector<std::string> const& column_names,
        std::vector<std::vector<std::string>> const& rows
    );

    std::string truncate(std::string const& str, size_t max_width);
    std::string colorize(std::string const& text, std::string const& color_code);

    FormatConfig config_;
};

} // namespace hegadb::test

#endif // HEGADB_TEST_RESULT_FORMATTER_H
