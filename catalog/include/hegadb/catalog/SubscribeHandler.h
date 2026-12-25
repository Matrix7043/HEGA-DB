#pragma once
#include "hegadb/catalog/EventPorts.h"
#include "hegadb/transport/types/CatalogTypes.h"
#include <functional>

namespace hegadb::catalog {
using SubscribeHandler = std::function<void(
    std::function<bool(transport::CatalogEvent const&)> emit,
    std::function<bool()> is_cancelled)>;

// The feed must outlive the returned handler.
SubscribeHandler makeSubscribeHandler(CatalogFeed& feed);
}
