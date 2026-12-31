#include "EmployeeDataGenerator.h"
#include "FileStorageWriter.h"

#include <hegadb/crypto/CompositeEncryption.h>
#include <hegadb/crypto/KeyManager.h>

#include <cstdlib>
#include <iostream>
#include <string>
#include <wordexp.h>

using namespace hegadb;
using namespace hegadb::test::fixtures;

std::string expandPath(std::string const& path) {
    wordexp_t exp_result;
    wordexp(path.c_str(), &exp_result, 0);
    std::string expanded = exp_result.we_wordv[0];
    wordfree(&exp_result);
    return expanded;
}

void displayBanner() {
    std::cout << "\n";
    std::cout << "=== HEGA-DB Integration Test Database Fixture ===\n\n";
}

void displayHelp() {
    std::cout << "Usage: setup_test_database [OPTIONS]\n\n";
    std::cout << "Options:\n";
    std::cout << "  --init-database     Initialize EMPLOYEES database with encrypted data\n";
    std::cout << "  --data-dir DIR      Data directory (default: ~/.hegadb/data)\n";
    std::cout << "  --catalog-dir DIR   Catalog directory (default: ~/.hegadb/catalog)\n";
    std::cout << "  --help              Display this help message\n\n";
}

int initializeDatabase(std::string const& data_dir, std::string const& catalog_dir) {
    try {
        std::string data_path = expandPath(data_dir);
        std::string catalog_path = expandPath(catalog_dir);
        std::string keys_path = expandPath("~/.hegadb/keys");

        std::cout << "[INIT]    Data directory: " << data_path << "\n";
        std::cout << "[INIT]    Catalog directory: " << catalog_path << "\n";
        std::cout << "[CRYPTO]  Initializing encryption with keys in: " << keys_path << "\n";

        auto encryption = std::make_shared<crypto::CompositeEncryption>(keys_path);

        EmployeeDataGenerator generator(encryption);
        auto schema = EmployeeDataGenerator::getEmployeesSchema();
        auto employees = EmployeeDataGenerator::generateSampleEmployees();

        std::vector<std::vector<std::string>> column_data(schema.columns().size());
        for (auto const& emp : employees) {
            column_data[0].push_back(std::to_string(emp.id));
            column_data[1].push_back(std::to_string(emp.age));
            column_data[2].push_back(std::to_string(emp.salary));
            column_data[3].push_back(emp.dept);
        }

        std::vector<crypto::OpenFHECiphertext> encrypted_columns;
        std::vector<std::string> column_names;
        std::vector<types::DataType> column_types;

        for (size_t i = 0; i < schema.columns().size(); ++i) {
            auto const& col_schema = schema.columns()[i];
            column_names.push_back(col_schema.name);
            column_types.push_back(col_schema.type);
            encrypted_columns.push_back(
                generator.encryptColumn(column_data[i], col_schema.type)
            );
        }

        FileStorageWriter writer(data_path);
        writer.writeTable(
            schema.name(),
            column_names,
            column_types,
            encrypted_columns,
            employees.size()
        );

        FileStorageWriter::writeManifest(schema, catalog_path, employees.size());
        std::cout << "[SETUP]   ✓ EMPLOYEES fixture initialized (" << employees.size() << " rows)\n";
        return 0;

    } catch (std::exception const& e) {
        std::cerr << "\n[ERROR]   " << e.what() << "\n";
        return 1;
    }
}

int main(int argc, char* argv[]) {
    displayBanner();

    std::string data_dir = "~/.hegadb/data";
    std::string catalog_dir = "~/.hegadb/catalog";
    bool init_db = false;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];

        if (arg == "--help" || arg == "-h") {
            displayHelp();
            return 0;
        } else if (arg == "--init-database") {
            init_db = true;
        } else if (arg == "--data-dir" && i + 1 < argc) {
            data_dir = argv[++i];
        } else if (arg == "--catalog-dir" && i + 1 < argc) {
            catalog_dir = argv[++i];
        } else {
            std::cerr << "Unknown option: " << arg << "\n";
            return 1;
        }
    }

    if (!init_db) {
        std::cerr << "No action specified. Use --init-database to create the database.\n";
        return 1;
    }

    return initializeDatabase(data_dir, catalog_dir);
}
