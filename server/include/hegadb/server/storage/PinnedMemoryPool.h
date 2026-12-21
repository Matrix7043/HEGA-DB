#ifndef PINNED_MEMORY_POOL_H
#define PINNED_MEMORY_POOL_H

#include <atomic>
#include <cstddef>
#include <span>

namespace hegadb::server::storage {

class PinnedMemoryPool {
public:
    explicit PinnedMemoryPool(size_t block_capacity_bytes);
    ~PinnedMemoryPool();

    PinnedMemoryPool(PinnedMemoryPool const&) = delete;
    PinnedMemoryPool& operator=(PinnedMemoryPool const&) = delete;

    [[nodiscard]] std::span<std::byte> get_primary_buffer() noexcept;
    [[nodiscard]] std::span<std::byte> get_secondary_buffer() noexcept;
    void swap_buffers() noexcept;

    [[nodiscard]] static std::size_t totalAllocatedBytes() noexcept;

private:
    size_t capacity_ { 0 };
    std::byte* primary_buf_ { nullptr };
    std::byte* secondary_buf_ { nullptr };
    static std::atomic<std::size_t> total_allocated_bytes_;
};

} // namespace hegadb::server::storage
#endif
