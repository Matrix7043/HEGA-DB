#ifndef ENGINE_PROTO_CONVERSION_H
#define ENGINE_PROTO_CONVERSION_H

#include "engine.pb.h"
#include "hegadb/transport/types/EngineTypes.h"

// The only place that knows both the wire messages and the transport structs.
// It copies and never judges: a malformed request arrives as it was sent, and
// the service rejects it.

namespace hegadb::transport::grpc {

void toProto(EngineRequest const& source, protocol::engine::EngineRequest* destination);
void toProto(EngineResultBatch const& source, protocol::engine::EngineResultBatch* destination);

EngineRequest fromProto(protocol::engine::EngineRequest const& source);
EngineResultBatch fromProto(protocol::engine::EngineResultBatch const& source);

}

#endif // !ENGINE_PROTO_CONVERSION_H
