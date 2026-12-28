#ifndef ENGINE_TRANSPORT_LIMITS_H
#define ENGINE_TRANSPORT_LIMITS_H

namespace hegadb::transport::grpc {

// gRPC refuses to receive messages over 4 MiB by default. A request holds
// whole tables, so both sides raise it, to the query transport's 64 MiB.
inline constexpr int kEngineMaxMessageBytes = 64 * 1024 * 1024;

}

#endif // !ENGINE_TRANSPORT_LIMITS_H
