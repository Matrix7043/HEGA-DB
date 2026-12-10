#include "hegadb/plaintext_query_engine/Expr.h"
#include "hegadb/plaintext_query_engine/Status.h"
#include "hegadb/plaintext_query_engine/Value.h"
#include <hegadb/plaintext_query_engine/Evaluate.h>
#include <type_traits>

namespace hegadb::plaintext {

namespace {

/*
template<class... Fs>
struct overloaded : Fs... {
    using Fs::operator()...;
};
template<class... Fs>
overloaded(Fs...) -> overloaded<Fs...>;
*/

template<typename T>
inline constexpr bool alwaysFalse = false;

}

// TODO: Complete the evaluate function
Result<Mask> evaluate(Expr const& expr, [[maybe_unused]] Table const& table)
{
    return std::visit(
        [](auto const& node) -> Result<Mask> {
            using T = std::decay_t<decltype(node)>;
            if constexpr (std::is_same_v<T, Literal>) {
                return Status::invalidArgument("expression cannot be literal '" + toString(node.value) + "'");
            } else if constexpr (std::is_same_v<T, ColumnRef>) {
                return Status::invalidArgument("expression cannot be a bare column '" + node.name + "'");
            } else if constexpr (std::is_same_v<T, Comparison>) {
                return Status();
            } else if constexpr (std::is_same_v<T, Logical>) {
                return Status();
            } else if constexpr (std::is_same_v<T, Not>) {
                return Status();
            } else {
                static_assert(alwaysFalse<T>, "typeOf: alternative of 'Expr' not handled");
            }
        },
        expr.node);
}

}
