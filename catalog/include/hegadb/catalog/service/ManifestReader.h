#pragma once

#include "hegadb/transport/types/CatalogTypes.h"

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace hegadb::catalog::service {

// The tables that storage holds, as described by its manifest files.
struct StorageSchema {
    std::map<std::string, transport::CatalogTable> tables;
    std::vector<std::string> unreadable_files;
};

// Reads every *.manifest.json in the directory. A missing directory has no tables.
StorageSchema readStorageSchema(std::filesystem::path const& manifest_directory);

}
