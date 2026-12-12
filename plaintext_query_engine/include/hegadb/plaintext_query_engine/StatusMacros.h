#ifndef PLAINTEXT_QUERY_ENGINE_STATUS_MACROS_H
#define PLAINTEXT_QUERY_ENGINE_STATUS_MACROS_H

#include <utility>

#define PQE_RETURN_IF_ERROR(expr)  \
    do {                           \
        auto pqe_status_ = (expr); \
        if (!pqe_status_.ok()) {   \
            return pqe_status_;    \
        }                          \
    } while (0)

#define PQE_CONCAT_IMPL(x, y) x##y
#define PQE_CONCAT(x, y) PQE_CONCAT_IMPL(x, y)

#define PQE_ASSIGN_OR_RETURN_IMPL(tmp, lhs, expr) \
    auto tmp = (expr);                            \
    if (!tmp.ok()) {                              \
        return tmp.status();                      \
    }                                             \
    lhs = std::move(tmp.value())

#define PQE_ASSIGN_OR_RETURN(lhs, expr) \
    PQE_ASSIGN_OR_RETURN_IMPL(PQE_CONCAT(pqe_result_, __LINE__), lhs, expr)

#endif // PLAINTEXT_QUERY_ENGINE_STATUS_MACROS_H
