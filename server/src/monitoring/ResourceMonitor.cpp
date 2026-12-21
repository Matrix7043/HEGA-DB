#include <hegadb/server/monitoring/ResourceMonitor.h>
#include <hegadb/server/storage/PinnedMemoryPool.h>

#include <charconv>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

#if defined(__unix__) || defined(__linux__)
#    include <sys/resource.h>
#    include <unistd.h>
#endif

#ifdef HEGADB_ENABLE_CUDA
#    include <cuda_runtime.h>
#endif

namespace hegadb::server::monitoring {

namespace {

#if defined(__linux__)
std::uint64_t readStatmRssBytes()
{
    std::ifstream in("/proc/self/statm");
    std::uint64_t size_pages = 0;
    std::uint64_t resident_pages = 0;
    if (in >> size_pages >> resident_pages) {
        long const page_size = ::sysconf(_SC_PAGESIZE);
        if (page_size > 0) {
            return resident_pages * static_cast<std::uint64_t>(page_size);
        }
    }
    return 0;
}

void readProcIo(std::uint64_t& read_bytes, std::uint64_t& write_bytes)
{
    std::ifstream in("/proc/self/io");
    if (!in.is_open()) {
        return;
    }
    std::string line;
    while (std::getline(in, line)) {
        if (line.rfind("read_bytes:", 0) == 0) {
            std::string_view sv(line.data() + 11, line.size() - 11);
            while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) {
                sv.remove_prefix(1);
            }
            std::from_chars(sv.data(), sv.data() + sv.size(), read_bytes);
        } else if (line.rfind("write_bytes:", 0) == 0) {
            std::string_view sv(line.data() + 12, line.size() - 12);
            while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) {
                sv.remove_prefix(1);
            }
            std::from_chars(sv.data(), sv.data() + sv.size(), write_bytes);
        }
    }
}

std::uint64_t readThreadCount()
{
    std::ifstream in("/proc/self/status");
    std::string line;
    while (std::getline(in, line)) {
        if (line.rfind("Threads:", 0) == 0) {
            std::string_view sv(line.data() + 8, line.size() - 8);
            while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) {
                sv.remove_prefix(1);
            }
            std::uint64_t threads = 0;
            std::from_chars(sv.data(), sv.data() + sv.size(), threads);
            return threads;
        }
    }
    return 0;
}

std::uint64_t countOpenFds()
{
    std::error_code ec;
    std::uint64_t count = 0;
    for (auto const& entry : std::filesystem::directory_iterator("/proc/self/fd", ec)) {
        (void)entry;
        ++count;
    }
    return ec ? 0 : count;
}
#endif

std::uint64_t timevalToUs(timeval const& tv)
{
    return static_cast<std::uint64_t>(tv.tv_sec) * 1000000ULL
        + static_cast<std::uint64_t>(tv.tv_usec);
}

} // namespace

ResourceSnapshot ResourceSnapshot::capture(bool include_process_counts)
{
    ResourceSnapshot snap;
    snap.pinned_pool_bytes = storage::PinnedMemoryPool::totalAllocatedBytes();

#if defined(__unix__) || defined(__linux__)
    rusage usage {};
    if (::getrusage(RUSAGE_SELF, &usage) == 0) {
        snap.user_cpu_us = timevalToUs(usage.ru_utime);
        snap.sys_cpu_us = timevalToUs(usage.ru_stime);
        snap.peak_rss_bytes = static_cast<std::uint64_t>(usage.ru_maxrss) * 1024ULL;
        snap.minor_faults = static_cast<std::uint64_t>(usage.ru_minflt);
        snap.major_faults = static_cast<std::uint64_t>(usage.ru_majflt);
        snap.voluntary_ctx_switches = static_cast<std::uint64_t>(usage.ru_nvcsw);
        snap.involuntary_ctx_switches = static_cast<std::uint64_t>(usage.ru_nivcsw);
    }
#endif

#if defined(__linux__)
    snap.rss_bytes = readStatmRssBytes();
    if (snap.rss_bytes == 0) {
        snap.rss_bytes = snap.peak_rss_bytes;
    }
    readProcIo(snap.io_read_bytes, snap.io_write_bytes);
    if (include_process_counts) {
        snap.threads = readThreadCount();
        snap.open_fds = countOpenFds();
    }
#else
    (void)include_process_counts;
    snap.rss_bytes = snap.peak_rss_bytes;
#endif

#ifdef HEGADB_ENABLE_CUDA
    std::size_t free_bytes = 0;
    std::size_t total_bytes = 0;
    if (cudaMemGetInfo(&free_bytes, &total_bytes) == cudaSuccess) {
        snap.has_cuda = true;
        snap.cuda_free_bytes = static_cast<std::uint64_t>(free_bytes);
        snap.cuda_total_bytes = static_cast<std::uint64_t>(total_bytes);
    }
#endif

    return snap;
}

ResourceDelta ResourceDelta::diff(
    ResourceSnapshot const& start,
    ResourceSnapshot const& end)
{
    ResourceDelta delta;
    auto diff_u64 = [](std::uint64_t a, std::uint64_t b) -> std::uint64_t {
        return (b >= a) ? (b - a) : 0;
    };

    delta.user_cpu_ms = static_cast<double>(diff_u64(start.user_cpu_us, end.user_cpu_us)) / 1000.0;
    delta.sys_cpu_ms = static_cast<double>(diff_u64(start.sys_cpu_us, end.sys_cpu_us)) / 1000.0;
    delta.delta_rss_kb = (static_cast<std::int64_t>(end.rss_bytes)
                             - static_cast<std::int64_t>(start.rss_bytes))
        / 1024;
    delta.delta_minor_faults = diff_u64(start.minor_faults, end.minor_faults);
    delta.delta_major_faults = diff_u64(start.major_faults, end.major_faults);
    delta.delta_io_read_bytes = diff_u64(start.io_read_bytes, end.io_read_bytes);
    delta.delta_io_write_bytes = diff_u64(start.io_write_bytes, end.io_write_bytes);
    return delta;
}

} // namespace hegadb::server::monitoring
