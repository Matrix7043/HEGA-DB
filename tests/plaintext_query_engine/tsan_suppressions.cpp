// Plan step 13: what ThreadSanitizer should not report in pqe_service_tests.
//
// The system's gRPC and spdlog libraries are compiled without ThreadSanitizer,
// so it can't see their locks and takes correct code for a race: thousands of
// times, even for reading a message that has arrived.
//
// Each line hides every report with that library or namespace anywhere in a
// stack. The last one is where gRPC calls our code, and our code calls gRPC.
// That also hides the handler whenever gRPC calls it. So a race in the handler
// must be looked for by a test that calls it from its own threads, without
// gRPC: OneHandlerServesManyThreads and ManyThreadsWhileMetricsAreRead.

// ThreadSanitizer's runtime calls this at start-up. In other builds nobody does.
extern "C" char const* __tsan_default_suppressions();

extern "C" char const* __tsan_default_suppressions()
{
    return "race:libgrpc\n"
           "race:libgpr\n"
           "race:libabsl_\n"
           "race:libcares\n"
           "race:libspdlog\n"
           "race:hegadb::transport::grpc::\n";
}
