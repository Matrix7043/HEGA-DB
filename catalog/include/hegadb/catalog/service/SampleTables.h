#pragma once

#include "hegadb/catalog/service/CatalogService.h"

namespace hegadb::catalog::service {

// "users" and "orders", for development and tests. They have no storage.
InitialTables sampleTables();

}
