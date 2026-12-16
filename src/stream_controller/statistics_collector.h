#pragma once

#include "stream_statistics.h"

struct Metrics : Counters {
    double generatedFps = 0;
    double pushedFps = 0;
    double rawMiBps = 0;
    int remainingMs = 0;
    std::int64_t lastPushMs = -1;
};

// One sampler per source. Repeated reads in the same interval reuse the rates.
class StatisticsCollector {
public:
    Metrics sample(const Counters&, const SourceConfig&, Clock::time_point now);
private:
    Clock::time_point sampled_ = Clock::now();
    Counters previous_;
    double generatedFps_ = 0;
    double pushedFps_ = 0;
};
