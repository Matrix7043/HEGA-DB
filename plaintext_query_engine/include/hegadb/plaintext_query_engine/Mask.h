#ifndef PLAINTEXT_QUERY_ENGINE_MASK_H
#define PLAINTEXT_QUERY_ENGINE_MASK_H

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace hegadb::plaintext {

using Mask = std::vector<std::uint8_t>;

// returns number of set rows
inline std::size_t countSet(Mask const& m)
{
    std::size_t count { 0 };
    for (auto const& r : m) {
        count += r ? 1 : 0;
    }
    return count;
}

inline Mask andMasks(Mask const& a, Mask const& b)
{
    assert(a.size() == b.size() && "masks must be of equal size for 'and' operation");
    Mask r(a.size(), 0);
    for (std::size_t i = 0; i < a.size(); i++) {
        r[i] = a[i] && b[i] ? 1 : 0;
    }
    return r;
}

inline Mask orMasks(Mask const& a, Mask const& b)
{
    assert(a.size() == b.size() && "masks must be of equal size for 'or' operation");
    Mask r(a.size(), 0);
    for (std::size_t i = 0; i < a.size(); i++) {
        r[i] = a[i] || b[i] ? 1 : 0;
    }
    return r;
}

inline Mask notMask(Mask const& a)
{
    Mask r(a.size(), 0);
    for (std::size_t i = 0; i < a.size(); i++) {
        r[i] = a[i] ? 0 : 1;
    }
    return r;
}

}

#endif // !PLAINTEXT_QUERY_ENGINE_MASK_H
