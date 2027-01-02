#pragma once

#include "hegadb/catalog/CatalogSnapshot.h"
#include "hegadb/catalog/service/ManifestReader.h"

#include <string>
#include <vector>

namespace hegadb::catalog::service {

// One line per difference, naming the table. Empty when both sides agree.
// Nullability is not compared because manifests do not record it.
std::vector<std::string> findMismatches(
    CatalogSnapshot const& catalog, StorageSchema const& storage);

}
