#pragma once
#include "hegadb/catalog/CatalogEvent.h"
#include <chrono>
#include <memory>
#include <optional>

namespace hegadb::catalog {
class CatalogPublisher {
public:
    virtual ~CatalogPublisher() = default;
    virtual void reset(std::shared_ptr<CatalogSnapshot const> initial) = 0;
    virtual void publish(CatalogEvent event, std::shared_ptr<CatalogSnapshot const> current) = 0;
};
class CatalogFeed {
public:
    virtual ~CatalogFeed() = default;
    virtual std::optional<CatalogEvent> waitForNext(SchemaVersion after, std::chrono::milliseconds timeout) = 0;
    virtual bool isStopped() const = 0;
};
}
