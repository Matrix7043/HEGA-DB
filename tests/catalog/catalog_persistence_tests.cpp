#include "hegadb/catalog/CatalogPersistence.h"
#include "hegadb/catalog/ColumnSchema.h"
#include "hegadb/catalog/TableSchema.h"
#include "hegadb/types/DataType.h"

#include <cassert>
#include <filesystem>
#include <iostream>
#include "hegadb/catalog/CatalogPersistence.h"
#include "hegadb/catalog/ColumnSchema.h"
#include "hegadb/catalog/TableSchema.h"
#include "hegadb/types/DataType.h"

#include <cassert>
#include <filesystem>
#include <iostream>
#include <string>
#include <unordered_map>

namespace {

using hegadb::catalog::CatalogPersistence;
using hegadb::catalog::CatalogSnapshot;
using hegadb::catalog::ColumnSchema;
using hegadb::catalog::TableSchema;
using hegadb::types::DataType;

std::filesystem::path freshPath(std::string const& name)
{
    auto folder = std::filesystem::temp_directory_path() / "hegadb_persistence_tests";
    std::filesystem::create_directories(folder);

    auto path = folder / (name + ".db");
    std::filesystem::remove(path);
    return path;
}

CatalogSnapshot makeCatalog()
{
    TableSchema users(
        "users",
        { ColumnSchema { .name = "id", .type = DataType::Integer, .nullable = false, .ordinal = 0 },
            ColumnSchema { .name = "name", .type = DataType::String, .nullable = true, .ordinal = 1 } });

    std::unordered_map<std::string, TableSchema> tables;
    tables.emplace("users", std::move(users));

    return CatalogSnapshot(7, std::move(tables));
}

void testNothingSavedYetReturnsNull()
{
    CatalogPersistence persistence(freshPath("nothing"));

    assert(persistence.load() == nullptr);

    std::cout << "[PASS] nothing saved yet returns null\n";
}

void testSavedCatalogIsLoadedBackTheSame()
{
    CatalogPersistence persistence(freshPath("same"));
    persistence.save(makeCatalog());

    auto loaded = persistence.load();

    assert(loaded != nullptr);
    assert(loaded->version() == 7);
    assert(loaded->tables().size() == 1);

    auto const* users = loaded->findTable("users");
    assert(users != nullptr);
    assert(users->columns().size() == 2);

    auto const* name = users->findColumn("name");
    assert(name != nullptr);
    assert(name->type == DataType::String);
    assert(name->nullable == true);
    assert(name->ordinal == 1);

    std::cout << "[PASS] saved catalog is loaded back the same\n";
}

void testSavingAgainReplacesThePreviousCatalog()
{
    CatalogPersistence persistence(freshPath("replace"));
    persistence.save(makeCatalog());
    persistence.save(CatalogSnapshot(8, {}));

    auto loaded = persistence.load();

    assert(loaded != nullptr);
    assert(loaded->version() == 8);
    assert(loaded->tables().empty());

    std::cout << "[PASS] saving again replaces the previous catalog\n";
}

void testCatalogSurvivesClosingTheFile()
{
    auto path = freshPath("reopen");

    {
        CatalogPersistence first(path);
        first.save(makeCatalog());
    }

    CatalogPersistence second(path);
    auto loaded = second.load();

    assert(loaded != nullptr);
    assert(loaded->version() == 7);
    assert(loaded->findTable("users") != nullptr);

    std::cout << "[PASS] catalog survives closing the file\n";
}

void testMissingFolderIsCreated()
{
    auto folder = std::filesystem::temp_directory_path() / "hegadb_persistence_tests" / "new_folder";
    std::filesystem::remove_all(folder);

    CatalogPersistence persistence(folder / "catalog.db");
    persistence.save(makeCatalog());

    assert(std::filesystem::exists(folder / "catalog.db"));

    std::cout << "[PASS] missing folder is created\n";
}

} // namespace

int main()
{
    testNothingSavedYetReturnsNull();
    testSavedCatalogIsLoadedBackTheSame();
    testSavingAgainReplacesThePreviousCatalog();
    testCatalogSurvivesClosingTheFile();
    testMissingFolderIsCreated();

    std::cout << "All catalog persistence tests passed\n";
    return 0;
}