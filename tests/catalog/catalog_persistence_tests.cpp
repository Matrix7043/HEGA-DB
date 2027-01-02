// End-to-end test of the catalog service with persistence.
//
// It follows one database file through its whole life: first start, changes,
// shutdown, restart, and the failure cases, and prints a log of each step.

#include "hegadb/catalog/CatalogPersistence.h"
#include "hegadb/catalog/CatalogSnapshot.h"
#include "hegadb/catalog/ColumnSchema.h"
#include "hegadb/catalog/TableSchema.h"
#include "hegadb/catalog/service/CatalogService.h"
#include "hegadb/catalog/service/SampleTables.h"
#include "hegadb/types/DataType.h"

#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

namespace {

using hegadb::catalog::CatalogPersistence;
using hegadb::catalog::CatalogSnapshot;
using hegadb::catalog::ColumnSchema;
using hegadb::catalog::TableSchema;
using hegadb::catalog::service::CatalogService;
using hegadb::types::DataType;

namespace fs = std::filesystem;

// ---------- Small helpers ----------

// Like assert, but it is never compiled out and it says which line failed.
#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::cerr << "[FAIL] line " << __LINE__ << ": " #condition << "\n";   \
            std::exit(1);                                                         \
        }                                                                         \
    } while (false)

void log(std::string const& message)
{
    std::cout << "[LOG]  " << message << "\n";
}

void scenario(std::string const& title)
{
    std::cout << "\n=== " << title << " ===\n";
}

void pass(std::string const& message)
{
    std::cout << "[PASS] " << message << "\n";
}

char const* typeName(DataType type)
{
    switch (type) {
    case DataType::Integer:
        return "INTEGER";
    case DataType::Float:
        return "FLOAT";
    case DataType::String:
        return "STRING";
    case DataType::Boolean:
        return "BOOLEAN";
    }
    return "?";
}

// Writes the catalog to the log: version, then each table with its columns.
void logCatalog(std::string const& label, CatalogSnapshot const& catalog)
{
    log(label + ": version " + std::to_string(catalog.version()) + ", "
        + std::to_string(catalog.tables().size()) + " table(s)");

    std::vector<std::string> names;
    for (auto const& [name, table] : catalog.tables()) {
        names.push_back(name);
    }
    std::sort(names.begin(), names.end());

    for (auto const& name : names) {
        std::string line = "         " + name + " (";
        bool first = true;
        auto const table = catalog.findTable(name);
        for (auto const& column : table->columns()) {
            line += (first ? "" : ", ") + column.name + " " + typeName(column.type);
            first = false;
        }
        log(line + ")");
    }
}

bool sameColumns(TableSchema const& a, TableSchema const& b)
{
    if (a.columns().size() != b.columns().size()) {
        return false;
    }

    for (std::size_t i = 0; i < a.columns().size(); ++i) {
        auto const& x = a.columns()[i];
        auto const& y = b.columns()[i];
        if (x.name != y.name || x.type != y.type || x.nullable != y.nullable || x.ordinal != y.ordinal) {
            return false;
        }
    }
    return true;
}

bool sameCatalog(CatalogSnapshot const& a, CatalogSnapshot const& b)
{
    if (a.version() != b.version() || a.tables().size() != b.tables().size()) {
        return false;
    }

    for (auto const& [name, table] : a.tables()) {
        auto const* other = b.findTable(name);
        if (other == nullptr || !sameColumns(table, *other)) {
            return false;
        }
    }
    return true;
}

// Opens the file with a separate connection and checks that what is on disk
// right now equals what the service holds in memory.
bool diskMatches(fs::path const& path, CatalogService const& service)
{
    CatalogPersistence reader(path);
    auto onDisk = reader.load();
    return onDisk != nullptr && sameCatalog(service.getCatalog(), *onDisk);
}

fs::path freshPath(std::string const& name)
{
    auto folder = fs::temp_directory_path() / "hegadb_end_to_end_tests";
    fs::create_directories(folder);

    auto path = folder / (name + ".db");
    fs::remove(path);
    return path;
}

TableSchema makeTable(std::string const& name)
{
    return TableSchema(
        name,
        { ColumnSchema { .name = "id", .type = DataType::Integer, .nullable = false, .ordinal = 0 },
            ColumnSchema { .name = "label", .type = DataType::String, .nullable = true, .ordinal = 1 } });
}

template <typename Function>
bool throws(Function function)
{
    try {
        function();
    } catch (std::exception const& error) {
        log(std::string("error reported: ") + error.what());
        return true;
    }
    return false;
}

// ---------- Scenario 1 to 4: the life of one database file ----------

void testLifeOfOneCatalogFile()
{
    auto path = freshPath("life");
    log("database file: " + path.string());

    // ----- Run 1: first start -----
    scenario("Run 1: first start, no file exists yet");
    CHECK(!fs::exists(path));
    log("file does not exist yet");

    std::unique_ptr<CatalogSnapshot> endOfRun1;
    {
        CatalogService service(path, nullptr, hegadb::catalog::service::sampleTables());
        logCatalog("catalog after first start", service.getCatalog());

        CHECK(service.getCatalogVersion() == 1);
        CHECK(service.getTable("users") != nullptr);
        CHECK(service.getTable("orders") != nullptr);
        CHECK(service.getTable("users")->columns().size() == 3);
        pass("first start serves the default catalog (users, orders, version 1)");

        CHECK(fs::exists(path));
        CHECK(diskMatches(path, service));
        pass("default catalog was written to disk on first start");

        scenario("Run 1: changes are written to disk as they happen");
        CHECK(service.createTable(makeTable("products")) == 2);
        log("created products -> version 2");
        CHECK(diskMatches(path, service));
        pass("disk matches memory after createTable");

        CHECK(service.dropTable("orders") == 3);
        log("dropped orders -> version 3");
        CHECK(diskMatches(path, service));
        pass("disk matches memory after dropTable");

        logCatalog("catalog at shutdown", service.getCatalog());
        endOfRun1 = std::make_unique<CatalogSnapshot>(service.getCatalog());
        log("shutting down (service object destroyed)");
    }

    // ----- Run 2: restart -----
    scenario("Run 2: restart, the service starts from the file");
    {
        CatalogService service(path, nullptr, hegadb::catalog::service::sampleTables());
        logCatalog("catalog loaded after restart", service.getCatalog());

        CHECK(sameCatalog(service.getCatalog(), *endOfRun1));
        CHECK(service.getCatalogVersion() == 3);
        CHECK(service.getTable("products") != nullptr);
        CHECK(service.getTable("users") != nullptr);
        CHECK(service.getTable("orders") == nullptr);
        pass("restart restores exactly what was there at shutdown");

        auto const products = service.getTable("products");
        CHECK(products->findColumn("label") != nullptr);
        CHECK(products->findColumn("label")->type == DataType::String);
        CHECK(products->findColumn("label")->nullable == true);
        CHECK(products->findColumn("label")->ordinal == 1);
        pass("column details (type, nullable, position) survive the restart");

        CHECK(service.createTable(makeTable("invoices")) == 4);
        log("created invoices -> version 4");
        CHECK(diskMatches(path, service));
        endOfRun1 = std::make_unique<CatalogSnapshot>(service.getCatalog());
        log("shutting down");
    }

    // ----- Run 3: second restart -----
    scenario("Run 3: second restart");
    {
        CatalogService service(path, nullptr, hegadb::catalog::service::sampleTables());
        logCatalog("catalog loaded after second restart", service.getCatalog());

        CHECK(sameCatalog(service.getCatalog(), *endOfRun1));
        CHECK(service.getCatalogVersion() == 4);
        CHECK(service.getTable("invoices") != nullptr);
        CHECK(service.getTable("orders") == nullptr);
        pass("changes made after a restart also survive the next restart");
    }

    // ----- Run 4: start and stop without changes -----
    scenario("Run 4: start and stop without any change");
    {
        CatalogService service(path, nullptr, hegadb::catalog::service::sampleTables());
        CHECK(service.getCatalogVersion() == 4);
    }
    {
        CatalogService service(path, nullptr, hegadb::catalog::service::sampleTables());
        CHECK(service.getCatalogVersion() == 4);
        CHECK(service.getTable("invoices") != nullptr);
    }
    pass("starting and stopping without changes leaves the catalog as it was");
}

// ---------- Scenario 5: rejected changes ----------

void testRejectedChangesAreNotSaved()
{
    scenario("Rejected changes are not saved");
    auto path = freshPath("rejected");

    {
        CatalogService service(path, nullptr, hegadb::catalog::service::sampleTables());

        CHECK(throws([&] { service.createTable(makeTable("users")); }));
        log("creating a table that already exists was rejected");

        CHECK(throws([&] { service.dropTable("no_such_table"); }));
        log("dropping a table that does not exist was rejected");

        CHECK(service.getCatalogVersion() == 1);
        CHECK(diskMatches(path, service));
        pass("rejected changes leave memory and disk unchanged");

        CHECK(service.createTable(makeTable("products")) == 2);
        CHECK(diskMatches(path, service));
        pass("the service keeps working after a rejected change");
    }

    CatalogService restarted(path, nullptr, hegadb::catalog::service::sampleTables());
    CHECK(restarted.getCatalogVersion() == 2);
    CHECK(restarted.getTable("products") != nullptr);
    pass("restart shows only the changes that were accepted");
}

// ---------- Scenario 6: an empty catalog stays empty ----------

void testEmptyCatalogIsNotReseeded()
{
    scenario("Dropping every table does not bring the defaults back");
    auto path = freshPath("empty");

    {
        CatalogService service(path, nullptr, hegadb::catalog::service::sampleTables());
        service.dropTable("users");
        service.dropTable("orders");
        logCatalog("catalog before shutdown", service.getCatalog());
    }

    CatalogService restarted(path, nullptr, hegadb::catalog::service::sampleTables());
    logCatalog("catalog after restart", restarted.getCatalog());

    CHECK(restarted.getCatalogVersion() == 3);
    CHECK(restarted.getCatalog().tables().empty());
    pass("an empty catalog is restored as empty, not replaced by the defaults");
}

// ---------- Scenario 7: several requests at once ----------

void testConcurrentChanges()
{
    scenario("Many changes at the same time");
    auto path = freshPath("concurrent");

    constexpr int kThreads = 4;
    constexpr int kTablesPerThread = 5;

    {
        CatalogService service(path, nullptr, hegadb::catalog::service::sampleTables());

        std::vector<std::thread> threads;
        for (int t = 0; t < kThreads; ++t) {
            threads.emplace_back([&service, t] {
                for (int i = 0; i < kTablesPerThread; ++i) {
                    service.createTable(makeTable("t" + std::to_string(t) + "_" + std::to_string(i)));
                }
            });
        }
        for (auto& thread : threads) {
            thread.join();
        }

        log("version after " + std::to_string(kThreads * kTablesPerThread)
            + " concurrent creates: " + std::to_string(service.getCatalogVersion()));

        CHECK(service.getCatalogVersion() == 1 + kThreads * kTablesPerThread);
        CHECK(service.getCatalog().tables().size() == 2 + kThreads * kTablesPerThread);
        CHECK(diskMatches(path, service));
        pass("concurrent changes all applied, and disk matches memory");
    }

    CatalogService restarted(path, nullptr, hegadb::catalog::service::sampleTables());
    CHECK(restarted.getCatalogVersion() == 1 + kThreads * kTablesPerThread);
    CHECK(restarted.getTable("t3_4") != nullptr);
    pass("all concurrent changes survive a restart");
}

// ---------- Scenario 8: service without a file ----------

void testServiceWithoutPathWritesNothing()
{
    scenario("A service without a path stays in memory");

    auto before = fs::exists("data/catalog.db");
    {
        CatalogService service(nullptr, hegadb::catalog::service::sampleTables());
        service.createTable(makeTable("products"));
        log("created products in the in-memory service");
    }

    CatalogService another(nullptr, hegadb::catalog::service::sampleTables());
    CHECK(another.getCatalogVersion() == 1);
    CHECK(another.getTable("products") == nullptr);
    CHECK(fs::exists("data/catalog.db") == before);
    pass("an in-memory service keeps nothing and writes no file");
}

// ---------- Scenario 9: a damaged file ----------

void testDamagedFileIsNeverOverwritten()
{
    scenario("A damaged file stops the service and is left untouched");
    auto path = freshPath("damaged");

    std::string garbage(4096, 'x');
    {
        std::ofstream out(path, std::ios::binary);
        out << garbage;
    }
    log("wrote 4096 bytes of garbage to the database file");

    CHECK(throws([&] { CatalogService service(path, nullptr, hegadb::catalog::service::sampleTables()); }));
    log("the service refused to start");

    std::ifstream in(path, std::ios::binary);
    std::string after((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(after == garbage);
    pass("the service refused to start and did not overwrite the damaged file");
}

// ---------- Scenario 10: the disk refuses the write ----------

void testWriteFailureIsReportedAndNotSaved()
{
    scenario("The disk refuses a write");

    if (geteuid() == 0) {
        log("running as root, which ignores file permissions: skipped");
        return;
    }

    auto path = freshPath("readonly");

    {
        CatalogService service(path, nullptr, hegadb::catalog::service::sampleTables());
        service.createTable(makeTable("products"));
    }
    log("saved a catalog with products (version 2), then made the file read-only");
    fs::permissions(path, fs::perms::owner_read, fs::perm_options::replace);

    {
        CatalogService service(path, nullptr, hegadb::catalog::service::sampleTables());
        CHECK(service.getCatalogVersion() == 2);

        CHECK(throws([&] { service.createTable(makeTable("late")); }));
        pass("a failed write is reported to the caller");
    }

    fs::permissions(path, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace);

    CatalogService restarted(path, nullptr, hegadb::catalog::service::sampleTables());
    CHECK(restarted.getCatalogVersion() == 2);
    CHECK(restarted.getTable("late") == nullptr);
    pass("the change that could not be written is not on disk after a restart");
}

} // namespace

int main()
{
    testLifeOfOneCatalogFile();
    testRejectedChangesAreNotSaved();
    testEmptyCatalogIsNotReseeded();
    testConcurrentChanges();
    testServiceWithoutPathWritesNothing();
    testDamagedFileIsNeverOverwritten();
    testWriteFailureIsReportedAndNotSaved();

    std::cout << "\nALL END-TO-END CHECKS PASSED\n";
    return 0;
}