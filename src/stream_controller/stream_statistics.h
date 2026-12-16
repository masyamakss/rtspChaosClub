#pragma once

#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "sourcecommands.h"

using Clock = std::chrono::steady_clock;

struct Counters {
    std::uint64_t generated = 0;
    std::uint64_t pushed = 0;
    std::uint64_t skipped = 0;
    std::uint64_t failed = 0;
    unsigned producers = 0;
    unsigned dropEvery = 0;
    Clock::time_point deadline{};
    Clock::time_point lastPush{};
};

// Data shared by the RTSP worker and HTTP control plane, independent of GStreamer.
class StreamStatistics {
public:
    void connected();
    void disconnected();
    bool inject(int durationMs, unsigned every, Clock::time_point now);
    void clearFault();
    bool shouldSkip(Clock::time_point now);
    void record(bool accepted, Clock::time_point now);
    Counters snapshot() const;
    void savePreview(const SourceConfig&, const std::vector<std::uint8_t>&);
    std::string preview() const;

private:
    mutable std::mutex mutex_;
    Counters counts_;
    unsigned phase_ = 0;
    std::string bitmap_;
};
