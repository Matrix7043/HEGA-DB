#pragma once

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <thread>

// Unlike assert(), stays active in Release builds.
#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            std::cerr << "CHECK failed: " #condition " at " << __FILE__ << ':' \
                      << __LINE__ << std::endl;                                \
            std::_Exit(1);                                                     \
        }                                                                      \
    } while (false)

namespace hegadb::test {

// Polls until done() is true. Returns false if the limit passes first.
template<typename Predicate>
bool waitUntil(Predicate done, std::chrono::seconds limit = std::chrono::seconds(45))
{
    auto const deadline = std::chrono::steady_clock::now() + limit;
    while (!done()) {
        if (std::chrono::steady_clock::now() > deadline)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return true;
}

}
