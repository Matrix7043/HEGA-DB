#include "support/Check.h"

#include "hegadb/catalog/service/CatalogService.h"
#include "hegadb/catalog/service/SampleTables.h"
#include "hegadb/catalog/service/SchemaComparison.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace hegadb::catalog::service;
namespace fs = std::filesystem;

namespace {

// Same layout as TableManifest::serialize in the server module.
void writeManifest(fs::path const& directory, std::string const& file, std::string const& text)
{
    std::ofstream(directory / (file + ".manifest.json")) << text;
}

std::string const users_manifest = R"({
  "table_name": "users",
  "total_records": 0,
  "dictionary": {
  },
  "columns": [
    { "name": "id", "type": "STRING", "scheme": "BFV", "slot_index": 0 },
    { "name": "name", "type": "STRING", "scheme": "BFV", "slot_index": 2 },
    { "name": "email", "type": "STRING", "scheme": "BFV", "slot_index": 1 }
  ],
  "segments": {
  }
}
)";

void testFreshCatalogIsEmpty(fs::path const& directory)
{
    auto const database = directory / "catalog.db";

    CHECK(CatalogService().getCatalog().tables().empty());
    CHECK(CatalogService(database).getCatalog().tables().empty());
    // Seeding applies to new databases only.
    CHECK(CatalogService(database, nullptr, sampleTables()).getCatalog().tables().empty());

    CatalogService fresh;
    CHECK(findMismatches(fresh.getCatalog(), readStorageSchema(directory / "missing")).empty());
}

void testMismatchesAreReported(fs::path const& directory)
{
    writeManifest(directory, "users", users_manifest);
    writeManifest(directory, "EXTRA",
        "\"table_name\": \"EXTRA\"\n"
        "{ \"name\": \"id\", \"type\": \"INTEGER\", \"scheme\": \"BFV\", \"slot_index\": 0 }\n");
    writeManifest(directory, "broken", "not a manifest");

    CatalogService service(nullptr, sampleTables());
    auto const report = findMismatches(service.getCatalog(), readStorageSchema(directory));

    std::vector<std::string> const expected {
        "table 'EXTRA': in storage but not in the catalog",
        "table 'orders': in the catalog but not in storage",
        "table 'users', column 'active': in the catalog but not in storage",
        "table 'users', column 'email': in storage but not in the catalog",
        "table 'users', column 'id': type is INTEGER in the catalog, STRING in storage",
        "table 'users', column 'name': position is 1 in the catalog, 2 in storage",
        "unreadable manifest: " + (directory / "broken.manifest.json").string(),
    };
    for (auto const& line : report)
        std::cout << "  " << line << '\n';
    CHECK(report == expected);
    CHECK(service.getCatalog().tables().size() == 2); // Nothing was changed.
}

}

int main()
{
    auto const directory = fs::temp_directory_path() / "hega_storage_check_tests";
    fs::remove_all(directory);
    fs::create_directories(directory);

    testFreshCatalogIsEmpty(directory);
    testMismatchesAreReported(directory);

    fs::remove_all(directory);
    std::cout << "All storage check tests passed.\n";
}
