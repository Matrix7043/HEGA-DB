#ifndef PLAINTEXT_QUERY_ENGINE_TESTS_LOG_CAPTURE_H
#define PLAINTEXT_QUERY_ENGINE_TESTS_LOG_CAPTURE_H

// Catches everything a piece of code logs (plan step 11): the project's
// logger at its most talkative level, and whatever is written straight to
// stdout or stderr, by us or by gRPC and protobuf.

#include <gtest/gtest.h>

#include <spdlog/logger.h>
#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace hegadb::plaintext::testing_support {

class LogCapture {
public:
    LogCapture()
        : previous_(spdlog::default_logger())
        , previousLevel_(spdlog::get_level())
    {
        auto logger = std::make_shared<spdlog::logger>(
            "capture", std::make_shared<spdlog::sinks::ostream_sink_mt>(stream_));
        logger->set_pattern("[%l] %v");
        spdlog::set_default_logger(std::move(logger));
        spdlog::set_level(spdlog::level::trace);
        ::testing::internal::CaptureStdout();
        ::testing::internal::CaptureStderr();
    }

    ~LogCapture()
    {
        finish();
    }

    LogCapture(LogCapture const&) = delete;
    LogCapture& operator=(LogCapture const&) = delete;

    // Stops capturing. Call it when nothing can log any more (server shut
    // down), then read the results.
    void finish()
    {
        if (finished_) {
            return;
        }
        finished_ = true;
        console_ = ::testing::internal::GetCapturedStdout() + ::testing::internal::GetCapturedStderr();
        spdlog::set_default_logger(previous_);
        spdlog::set_level(previousLevel_);
    }

    // Lines of the logger, as "[level] text".
    std::vector<std::string> lines() const
    {
        std::vector<std::string> result;
        std::istringstream input(stream_.str());
        for (std::string line; std::getline(input, line);) {
            result.push_back(line);
        }
        return result;
    }

    // Logger and console together.
    std::string everything() const
    {
        return stream_.str() + console_;
    }

private:
    std::shared_ptr<spdlog::logger> previous_;
    spdlog::level::level_enum previousLevel_;
    std::ostringstream stream_;
    std::string console_;
    bool finished_ { false };
};

} // namespace hegadb::plaintext::testing_support

#endif // PLAINTEXT_QUERY_ENGINE_TESTS_LOG_CAPTURE_H
