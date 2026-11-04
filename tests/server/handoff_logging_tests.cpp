#include <gtest/gtest.h>
#include <hegadb/server/handoff/DefaultHandoffPolicy.h>
#include <hegadb/server/handoff/HandoffPolicy.h>
#include <hegadb/server/handoff/HandoffContext.h>
#include <hegadb/server/handoff/HandoffDecision.h>
#include <hegadb/server/metrics/ComponentLogger.h>
#include <hegadb/server/metrics/ServerMetricsRegistry.h>
#include <hegadb/server/metrics/MetricsUpdater.h>
#include <hegadb/logging/Logger.h>
#include <hegadb/logging/LoggingConfig.h>
#include <spdlog/spdlog.h>
#include <thread>
#include <chrono>

using namespace hegadb;
using namespace hegadb::server;

// ============================================================================
// Custom Test Policy that makes decisions based on CPU usage
// ============================================================================
class TestHandoffPolicy : public handoff::HandoffPolicy {
protected:
    handoff::HandoffDecision evaluate(handoff::HandoffContext const& ctx) const override {
        auto logger = metrics::ComponentLogger::get("handoff");
        
        logger->info("TestHandoffPolicy::evaluate called");
        logger->debug("  Server CPU usage: {:.2f}%", ctx.server_metrics.cpu_utilization_pct);
        logger->debug("  Predicate depth: {}", ctx.predicate_depth);
        logger->debug("  Num predicates: {}", ctx.num_predicates);
        
        // Simple rule: if server CPU > 50%, delegate to client
        if (ctx.server_metrics.cpu_utilization_pct > 50.0) {
            logger->info("CPU usage high ({:.2f}%), delegating to CLIENT", 
                        ctx.server_metrics.cpu_utilization_pct);
            return handoff::HandoffDecision::ExecuteOnClient;
        }
        
        logger->info("CPU usage acceptable ({:.2f}%), executing on SERVER", 
                    ctx.server_metrics.cpu_utilization_pct);
        return handoff::HandoffDecision::ExecuteOnServer;
    }
};

// ============================================================================
// Test Fixture
// ============================================================================
class HandoffLoggingTest : public ::testing::Test {
protected:
    void SetUp() override {
        // Initialize logging
        logging::LoggingConfig config;
        config.console_enabled = true;
        config.level = spdlog::level::debug;
        logging::initialize(config);
        
        // Configure component loggers
        metrics::ComponentLogger::applyConfig(config);
        
        logging::info("=== Starting HandoffLoggingTest ===");
    }
    
    void TearDown() override {
        logging::info("=== Finished HandoffLoggingTest ===\n");
    }
};

// ============================================================================
// Test: Default Policy Always Returns ExecuteOnServer
// ============================================================================
TEST_F(HandoffLoggingTest, DefaultPolicyAlwaysExecutesOnServer) {
    logging::info("TEST: DefaultPolicyAlwaysExecutesOnServer");
    
    handoff::DefaultHandoffPolicy policy;
    handoff::HandoffContext ctx;
    
    // Set various server conditions
    ctx.server_metrics.cpu_utilization_pct = 90.0;  // Even with high CPU
    ctx.predicate_depth = 10;  // Complex query
    
    auto decision = policy.decide(ctx);
    
    EXPECT_EQ(decision, handoff::HandoffDecision::ExecuteOnServer);
    logging::info("DefaultPolicy returned ExecuteOnServer (as expected)");
}

// ============================================================================
// Test: Custom Policy With Low CPU (Execute on Server)
// ============================================================================
TEST_F(HandoffLoggingTest, CustomPolicyLowCpuExecutesOnServer) {
    logging::info("TEST: CustomPolicyLowCpuExecutesOnServer");
    
    // Simulate low CPU usage
    auto& registry = metrics::ServerMetricsRegistry::instance();
    registry.update([](metrics::ServerMetrics& m) {
        m.cpu_utilization_pct = 30.0;  // Low CPU
    });
    
    TestHandoffPolicy policy;
    handoff::HandoffContext ctx;
    ctx.server_metrics = registry.snapshot();
    ctx.predicate_depth = 3;
    ctx.num_predicates = 2;
    
    auto decision = policy.decide(ctx);
    
    EXPECT_EQ(decision, handoff::HandoffDecision::ExecuteOnServer);
    logging::info("CustomPolicy returned ExecuteOnServer with low CPU");
}

// ============================================================================
// Test: Custom Policy With High CPU (Delegate to Client)
// ============================================================================
TEST_F(HandoffLoggingTest, CustomPolicyHighCpuDelegatesToClient) {
    logging::info("TEST: CustomPolicyHighCpuDelegatesToClient");
    
    // Simulate high CPU usage
    auto& registry = metrics::ServerMetricsRegistry::instance();
    registry.update([](metrics::ServerMetrics& m) {
        m.cpu_utilization_pct = 80.0;  // High CPU
    });
    
    TestHandoffPolicy policy;
    handoff::HandoffContext ctx;
    ctx.server_metrics = registry.snapshot();
    ctx.predicate_depth = 3;
    ctx.num_predicates = 2;
    
    auto decision = policy.decide(ctx);
    
    EXPECT_EQ(decision, handoff::HandoffDecision::ExecuteOnClient);
    logging::info("CustomPolicy returned ExecuteOnClient with high CPU");
}

// ============================================================================
// Test: Component Logging Outputs
// ============================================================================
TEST_F(HandoffLoggingTest, ComponentLoggingWorks) {
    logging::info("TEST: ComponentLoggingWorks");
    
    auto executor_logger = metrics::ComponentLogger::get("executor");
    auto evaluator_logger = metrics::ComponentLogger::get("evaluator");
    auto filter_logger = metrics::ComponentLogger::get("filter");
    auto storage_logger = metrics::ComponentLogger::get("storage");
    auto handoff_logger = metrics::ComponentLogger::get("handoff");
    auto receiver_logger = metrics::ComponentLogger::get("receiver");
    
    ASSERT_NE(executor_logger, nullptr);
    ASSERT_NE(evaluator_logger, nullptr);
    ASSERT_NE(filter_logger, nullptr);
    ASSERT_NE(storage_logger, nullptr);
    ASSERT_NE(handoff_logger, nullptr);
    ASSERT_NE(receiver_logger, nullptr);
    
    // Test logging from each component
    executor_logger->info("Executor component logging test");
    evaluator_logger->debug("Evaluator component logging test");
    filter_logger->info("Filter component logging test");
    storage_logger->debug("Storage component logging test");
    handoff_logger->info("Handoff component logging test");
    receiver_logger->info("Receiver component logging test");
    
    logging::info("All component loggers working correctly");
}

// ============================================================================
// Test: Metrics Updates
// ============================================================================
TEST_F(HandoffLoggingTest, MetricsUpdateCorrectly) {
    logging::info("TEST: MetricsUpdateCorrectly");
    
    auto& registry = metrics::ServerMetricsRegistry::instance();
    
    // Get initial snapshot
    auto initial = registry.snapshot();
    logging::info("Initial metrics:");
    logging::info("  Total queries: {}", initial.total_queries_executed);
    logging::info("  CPU usage: {:.2f}%", initial.cpu_utilization_pct);
    
    // Update metrics
    registry.update([](metrics::ServerMetrics& m) {
        m.total_queries_executed += 5;
        m.avg_query_latency_ms = 123.45;
        m.avg_he_ops_per_query = 20.0;
        m.cpu_utilization_pct = 45.5;
    });
    
    // Get updated snapshot
    auto updated = registry.snapshot();
    logging::info("Updated metrics:");
    logging::info("  Total queries: {}", updated.total_queries_executed);
    logging::info("  Avg latency: {:.2f} ms", updated.avg_query_latency_ms);
    logging::info("  Avg HE ops: {:.2f}", updated.avg_he_ops_per_query);
    logging::info("  CPU usage: {:.2f}%", updated.cpu_utilization_pct);
    
    EXPECT_EQ(updated.total_queries_executed, initial.total_queries_executed + 5);
    EXPECT_DOUBLE_EQ(updated.avg_query_latency_ms, 123.45);
    EXPECT_DOUBLE_EQ(updated.avg_he_ops_per_query, 20.0);
    EXPECT_DOUBLE_EQ(updated.cpu_utilization_pct, 45.5);
}

// ============================================================================
// Test: RAII Timers Update Metrics
// ============================================================================
TEST_F(HandoffLoggingTest, RaiiTimersUpdateMetrics) {
    logging::info("TEST: RaiiTimersUpdateMetrics");
    
    auto& registry = metrics::ServerMetricsRegistry::instance();
    auto initial = registry.snapshot();
    
    // Test QueryTimer
    {
        logging::info("Creating QueryTimer scope...");
        metrics::QueryTimer timer;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        logging::info("QueryTimer scope ending (should update metrics)...");
    }
    
    auto after_query = registry.snapshot();
    EXPECT_GT(after_query.total_queries_executed, initial.total_queries_executed);
    logging::info("Queries executed: {} -> {}", 
                 initial.total_queries_executed, 
                 after_query.total_queries_executed);
    
    // Test HEOpCounter
    {
        logging::info("Creating HEOpCounter with 10 mults, 5 adds, depth 3...");
        metrics::HEOpCounter counter(10, 5, 3);
        logging::info("HEOpCounter scope ending (should update metrics)...");
    }
    
    auto after_he = registry.snapshot();
    logging::info("HE metrics updated");
    
    // Test FilterTimer
    {
        logging::info("Creating FilterTimer scope...");
        metrics::FilterTimer timer;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        logging::info("FilterTimer scope ending (should update metrics)...");
    }
    
    auto after_filter = registry.snapshot();
    EXPECT_GT(after_filter.total_predicates_evaluated, after_he.total_predicates_evaluated);
    logging::info("Predicates evaluated: {} -> {}", 
                 after_he.total_predicates_evaluated,
                 after_filter.total_predicates_evaluated);
    
    // Test StorageTimer
    {
        logging::info("Creating StorageTimer with 100 rows...");
        metrics::StorageTimer timer(100);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        logging::info("StorageTimer scope ending (should update metrics)...");
    }
    
    auto final = registry.snapshot();
    EXPECT_GT(final.total_batches_loaded, after_filter.total_batches_loaded);
    logging::info("Batches loaded: {} -> {}", 
                 after_filter.total_batches_loaded,
                 final.total_batches_loaded);
}

// ============================================================================
// Test: Failed Query Marks Metrics
// ============================================================================
TEST_F(HandoffLoggingTest, FailedQueryUpdatesMetrics) {
    logging::info("TEST: FailedQueryUpdatesMetrics");
    
    auto& registry = metrics::ServerMetricsRegistry::instance();
    auto initial = registry.snapshot();
    
    {
        metrics::QueryTimer timer;
        timer.markFailed();
        logging::info("Marked query as failed");
    }
    
    auto after_fail = registry.snapshot();
    EXPECT_GT(after_fail.total_queries_failed, initial.total_queries_failed);
    logging::info("Failed queries: {} -> {}", 
                 initial.total_queries_failed,
                 after_fail.total_queries_failed);
}

// ============================================================================
// Main
// ============================================================================
int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
    
    std::cout << "\n";
    std::cout << "===============================================\n";
    std::cout << "  HANDOFF MECHANISM & LOGGING TESTS\n";
    std::cout << "===============================================\n";
    std::cout << "\n";
    std::cout << "This test suite demonstrates:\n";
    std::cout << "  1. Default handoff policy (always server)\n";
    std::cout << "  2. Custom handoff policy (CPU-based)\n";
    std::cout << "  3. Component-specific logging\n";
    std::cout << "  4. Metrics collection & updates\n";
    std::cout << "  5. RAII timer behavior\n";
    std::cout << "\n";
    std::cout << "Watch the console for detailed logging output!\n";
    std::cout << "===============================================\n\n";
    
    return RUN_ALL_TESTS();
}
