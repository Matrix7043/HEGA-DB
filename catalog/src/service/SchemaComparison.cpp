#include "hegadb/catalog/service/SchemaComparison.h"

#include "hegadb/catalog/CatalogAdapter.h"

#include <algorithm>

namespace hegadb::catalog::service {

namespace {

using Report = std::vector<std::string>;

transport::CatalogColumn const* findColumn(
    transport::CatalogTable const& table, std::string const& name)
{
    auto const found = std::ranges::find(table.columns, name, &transport::CatalogColumn::name);
    return found == table.columns.end() ? nullptr : &*found;
}

void compareColumns(
    transport::CatalogTable const& catalog, transport::CatalogTable const& storage, Report& report)
{
    auto const table = "table '" + catalog.name + "', column '";

    for (auto const& column : catalog.columns) {
        auto const prefix = table + column.name + "': ";
        auto const* stored = findColumn(storage, column.name);

        if (!stored) {
            report.push_back(prefix + "in the catalog but not in storage");
            continue;
        }
        if (column.data_type != stored->data_type) {
            report.push_back(prefix + "type is " + column.data_type + " in the catalog, "
                + stored->data_type + " in storage");
        }
        if (column.ordinal != stored->ordinal) {
            report.push_back(prefix + "position is " + std::to_string(column.ordinal)
                + " in the catalog, " + std::to_string(stored->ordinal) + " in storage");
        }
    }

    for (auto const& column : storage.columns) {
        if (!findColumn(catalog, column.name)) {
            report.push_back(table + column.name + "': in storage but not in the catalog");
        }
    }
}

}

std::vector<std::string> findMismatches(
    CatalogSnapshot const& catalog, StorageSchema const& storage)
{
    Report report;

    for (auto const& [name, table] : catalog.tables()) {
        auto const stored = storage.tables.find(name);
        if (stored == storage.tables.end()) {
            report.push_back("table '" + name + "': in the catalog but not in storage");
        } else {
            compareColumns(CatalogAdapter::toTransport(table), stored->second, report);
        }
    }

    for (auto const& [name, table] : storage.tables) {
        if (!catalog.findTable(name)) {
            report.push_back("table '" + name + "': in storage but not in the catalog");
        }
    }

    for (auto const& file : storage.unreadable_files) {
        report.push_back("unreadable manifest: " + file);
    }

    std::ranges::sort(report);
    return report;
}

}
