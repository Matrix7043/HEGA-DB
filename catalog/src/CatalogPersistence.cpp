#include "hegadb/catalog/CatalogPersistence.h"

#include "hegadb/catalog/ColumnSchema.h"
#include "hegadb/catalog/TableSchema.h"
#include "hegadb/types/DataType.h"

#include <sqlite3.h>

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace hegadb::catalog {

namespace {

using ColumnsByTable = std::unordered_map<std::string, std::vector<ColumnSchema>>;

//type conversion to text for sqlite storage and vice versa

types::DataType textToDataType(std::string const& text)
{
    if (text == "INTEGER")
        return types::DataType::Integer;
    if (text == "FLOAT")
        return types::DataType::Float;
    if (text == "STRING")
        return types::DataType::String;
    if (text == "BOOLEAN")
        return types::DataType::Boolean;
    throw std::runtime_error("Unknown stored data type: " + text);
}

char const* dataTypeToText(types::DataType type)
{
    switch (type) {
    case types::DataType::Integer:
        return "INTEGER";
    case types::DataType::Float:
        return "FLOAT";
    case types::DataType::String:
        return "STRING";
    case types::DataType::Boolean:
        return "BOOLEAN";
    }
    throw std::runtime_error("Unknown data type");
}

// ---------- Running SQL ----------

[[noreturn]] void fail(sqlite3* db, std::string const& what)
{
    throw std::runtime_error("Catalog persistence: " + what + ": " + sqlite3_errmsg(db));
}

void exec(sqlite3* db, char const* sql)
{
    if (sqlite3_exec(db, sql, nullptr, nullptr, nullptr) != SQLITE_OK) {
        fail(db, "sql failed");
    }
}

class Statement {
public:
    Statement(sqlite3* db, char const* sql)
        : db_(db)
    {
        if (sqlite3_prepare_v2(db_, sql, -1, &stmt_, nullptr) != SQLITE_OK) {
            fail(db_, "prepare failed");
        }
    }

    ~Statement() { sqlite3_finalize(stmt_); }

    Statement(Statement const&) = delete;
    Statement& operator=(Statement const&) = delete;

    void bindText(int index, std::string const& value)
    {
        if (sqlite3_bind_text(stmt_, index, value.c_str(), -1, SQLITE_TRANSIENT) != SQLITE_OK) {
            fail(db_, "bind failed");
        }
    }

    void bindInt(int index, std::int64_t value)
    {
        if (sqlite3_bind_int64(stmt_, index, value) != SQLITE_OK) {
            fail(db_, "bind failed");
        }
    }

    bool nextRow()
    {
        int result = sqlite3_step(stmt_);
        if (result == SQLITE_ROW)
            return true;
        if (result == SQLITE_DONE)
            return false;
        fail(db_, "step failed");
    }

    std::string text(int column) const
    {
        auto const* value = sqlite3_column_text(stmt_, column);
        return value ? reinterpret_cast<char const*>(value) : std::string {};
    }

    std::int64_t integer(int column) const { return sqlite3_column_int64(stmt_, column); }

private:
    sqlite3* db_;
    sqlite3_stmt* stmt_ = nullptr;
};

// ---------- One function per database job ----------

void createSchema(sqlite3* db)
{
    exec(db,
        "CREATE TABLE IF NOT EXISTS catalog_version ("
        "  version INTEGER NOT NULL);"
        "CREATE TABLE IF NOT EXISTS catalog_tables ("
        "  name TEXT PRIMARY KEY);"
        "CREATE TABLE IF NOT EXISTS catalog_columns ("
        "  table_name  TEXT NOT NULL,"
        "  column_name TEXT NOT NULL,"
        "  data_type   TEXT NOT NULL,"
        "  nullable    INTEGER NOT NULL,"
        "  ordinal     INTEGER NOT NULL,"
        "  PRIMARY KEY (table_name, column_name));");
}

void clearCatalog(sqlite3* db)
{
    exec(db,
        "DELETE FROM catalog_columns;"
        "DELETE FROM catalog_tables;"
        "DELETE FROM catalog_version;");
}

void insertTable(sqlite3* db, std::string const& table_name)
{
    Statement statement(db, "INSERT INTO catalog_tables (name) VALUES (?1);");
    statement.bindText(1, table_name);
    statement.nextRow();
}

void insertColumn(sqlite3* db, std::string const& table_name, ColumnSchema const& column)
{
    Statement statement(db,
        "INSERT INTO catalog_columns (table_name, column_name, data_type, nullable, ordinal) "
        "VALUES (?1, ?2, ?3, ?4, ?5);");
    statement.bindText(1, table_name);
    statement.bindText(2, column.name);
    statement.bindText(3, dataTypeToText(column.type));
    statement.bindInt(4, column.nullable ? 1 : 0);
    statement.bindInt(5, static_cast<std::int64_t>(column.ordinal));
    statement.nextRow();
}

void writeVersion(sqlite3* db, SchemaVersion version)
{
    Statement statement(db, "INSERT INTO catalog_version (version) VALUES (?1);");
    statement.bindInt(1, static_cast<std::int64_t>(version));
    statement.nextRow();
}

std::optional<SchemaVersion> readVersion(sqlite3* db)
{
    Statement statement(db, "SELECT version FROM catalog_version;");
    if (!statement.nextRow()) {
        return std::nullopt;
    }
    return static_cast<SchemaVersion>(statement.integer(0));
}

ColumnsByTable readTables(sqlite3* db)
{
    ColumnsByTable tables;

    Statement statement(db, "SELECT name FROM catalog_tables;");
    while (statement.nextRow()) {
        tables[statement.text(0)];
    }

    return tables;
}

void readColumns(sqlite3* db, ColumnsByTable& tables)
{
    Statement statement(db,
        "SELECT table_name, column_name, data_type, nullable, ordinal "
        "FROM catalog_columns ORDER BY ordinal;");

    while (statement.nextRow()) {
        tables[statement.text(0)].push_back(ColumnSchema {
            .name = statement.text(1),
            .type = textToDataType(statement.text(2)),
            .nullable = statement.integer(3) != 0,
            .ordinal = static_cast<std::size_t>(statement.integer(4)) });
    }
}

} // namespace

//writing into the disk

CatalogPersistence::CatalogPersistence(std::filesystem::path db_path)
{
    if (db_path.has_parent_path()) {
        std::filesystem::create_directories(db_path.parent_path());
    }

    if (sqlite3_open(db_path.string().c_str(), &db_) != SQLITE_OK) {
        std::string message = db_ ? sqlite3_errmsg(db_) : "out of memory";
        sqlite3_close(db_);
        throw std::runtime_error("cannot open file: " + message);
    }

    try {
        createSchema(db_);
    } catch (...) {
        sqlite3_close(db_);
        throw;
    }
}

CatalogPersistence::~CatalogPersistence()
{
    sqlite3_close(db_);
}

//getting schema from the disk


//making catalog snapshot
std::shared_ptr<CatalogSnapshot const> CatalogPersistence::load()
{
    auto version = readVersion(db_);
    if (!version) {
        return nullptr;
    }

    auto columns_by_table = readTables(db_);
    readColumns(db_, columns_by_table);

    std::unordered_map<std::string, TableSchema> tables;
    for (auto& [name, columns] : columns_by_table) {
        tables.emplace(name, TableSchema(name, std::move(columns)));
    }

    return std::make_shared<CatalogSnapshot>(*version, std::move(tables));
}

void CatalogPersistence::save(CatalogSnapshot const& snapshot)
{
    exec(db_, "BEGIN IMMEDIATE;");

    try {
        clearCatalog(db_);

        for (auto const& [name, table] : snapshot.tables()) {
            insertTable(db_, name);

            for (auto const& column : table.columns()) {
                insertColumn(db_, name, column);
            }
        }

        writeVersion(db_, snapshot.version());
        exec(db_, "COMMIT;");
    } catch (...) {
        sqlite3_exec(db_, "ROLLBACK;", nullptr, nullptr, nullptr);
        throw;
    }
}

} // namespace hegadb::catalog