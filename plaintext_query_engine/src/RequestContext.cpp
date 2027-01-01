#include <hegadb/plaintext_query_engine/RequestContext.h>

#include <chrono>
#include <cstddef>
#include <string>
#include <string_view>

namespace hegadb::plaintext {

namespace {

constexpr std::size_t kMaxRequestIdLength = 64;
constexpr std::string_view kAllowedCharacters = "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
                                                "abcdefghijklmnopqrstuvwxyz"
                                                "0123456789-_.";

}

std::string loggableRequestId(std::string const& requestId)
{
    bool const goodLength = !requestId.empty() && requestId.size() <= kMaxRequestIdLength;
    if (!goodLength || requestId.find_first_not_of(kAllowedCharacters) != std::string::npos) {
        return "<invalid>";
    }
    return requestId;
}

RequestContext makeRequestContext(std::string const& requestId, std::size_t tableCount)
{
    RequestContext context;
    context.requestId = loggableRequestId(requestId);
    context.start = std::chrono::steady_clock::now();
    context.tableCount = tableCount;
    return context;
}

}
