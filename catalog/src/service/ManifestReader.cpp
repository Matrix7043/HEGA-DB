#include "hegadb/catalog/service/ManifestReader.h"

#include <fstream>
#include <iterator>
#include <optional>
#include <regex>

namespace hegadb::catalog::service {

namespace {

// The layout is defined by TableManifest::serialize in the server module.
std::regex const table_name_pattern(R"re("table_name"\s*:\s*"([^"]+)")re");
std::regex const column_pattern(
    R"re(\{\s*"name"\s*:\s*"([^"]+)"\s*,\s*"type"\s*:\s*"([^"]+)"\s*,)re"
    R"re(\s*"scheme"\s*:\s*"[^"]*"\s*,\s*"slot_index"\s*:\s*(\d{1,9})\s*\})re");

std::optional<transport::CatalogTable> readManifest(std::filesystem::path const& path)
{
    std::ifstream file(path);
    std::string const text { std::istreambuf_iterator<char>(file), { } };

    std::smatch name;
    if (!std::regex_search(text, name, table_name_pattern))
        return std::nullopt;

    transport::CatalogTable table { name[1], { } };
    for (std::sregex_iterator column(text.begin(), text.end(), column_pattern), end; column != end;
        ++column) {
        table.columns.push_back({ (*column)[1], (*column)[2], false, std::stoull((*column)[3]) });
    }

    if (table.columns.empty())
        return std::nullopt;
    return table;
}

bool isManifest(std::filesystem::path const& path)
{
    return path.filename().string().ends_with(".manifest.json");
}

}

StorageSchema readStorageSchema(std::filesystem::path const& manifest_directory)
{
    StorageSchema storage;
    if (!std::filesystem::exists(manifest_directory))
        return storage;

    for (auto const& entry : std::filesystem::directory_iterator(manifest_directory)) {
        if (!isManifest(entry.path()))
            continue;

        if (auto table = readManifest(entry.path())) {
            auto name = table->name;
            storage.tables.emplace(std::move(name), std::move(*table));
        } else {
            storage.unreadable_files.push_back(entry.path().string());
        }
    }
    return storage;
}

}
