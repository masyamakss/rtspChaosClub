#include "statistics_collector.h"

#include <algorithm>
#include <cstring>

using namespace std::chrono;

void StreamStatistics::connected() {
    std::lock_guard lock(mutex_);
    ++counts_.producers;
}

void StreamStatistics::disconnected() {
    std::lock_guard lock(mutex_);
    if (--counts_.producers == 0) counts_.dropEvery = 0;
}

bool StreamStatistics::inject(int durationMs, unsigned every, Clock::time_point now) {
    std::lock_guard lock(mutex_);
    if (!counts_.producers || counts_.lastPush == Clock::time_point{}) return false;
    counts_.deadline = now + milliseconds(durationMs);
    counts_.dropEvery = every;
    phase_ = 0;
    return true;
}

void StreamStatistics::clearFault() {
    std::lock_guard lock(mutex_);
    counts_.dropEvery = 0;
}

bool StreamStatistics::shouldSkip(Clock::time_point now) {
    std::lock_guard lock(mutex_);
    ++counts_.generated;
    if (now >= counts_.deadline) counts_.dropEvery = 0;
    if (!counts_.dropEvery || ++phase_ < counts_.dropEvery) return false;
    phase_ = 0;
    ++counts_.skipped;
    return true;
}

void StreamStatistics::record(bool accepted, Clock::time_point now) {
    std::lock_guard lock(mutex_);
    if (accepted) {
        ++counts_.pushed;
        counts_.lastPush = now;
    } else {
        ++counts_.failed;
    }
}

Counters StreamStatistics::snapshot() const {
    std::lock_guard lock(mutex_);
    return counts_;
}

void StreamStatistics::savePreview(const SourceConfig& config, const std::vector<std::uint8_t>& frame) {
    // 24-bit top-down BMP. BGR matches appsrc and 320*3 is already DWORD aligned.
    constexpr int width = 320, height = 180, bytes = width * height * 3;
    std::string bmp(54 + bytes, '\0');
    auto field = [&](int pos, std::uint32_t value) {
        for (int i = 0; i < 4; ++i) bmp[pos + i] = static_cast<char>(value >> (8 * i));
    };
    bmp[0] = 'B';
    bmp[1] = 'M';
    field(2, bmp.size());
    field(10, 54);
    field(14, 40);
    field(18, width);
    field(22, -height);
    field(26, 1 | (24 << 16));
    field(34, bytes);
    for (int y = 0; y < height; ++y) {
        const int row = (y * config.height / height) * config.width;
        for (int x = 0; x < width; ++x) {
            const int src = row + x * config.width / width;
            std::memcpy(&bmp[54 + 3 * (y * width + x)], frame.data() + 3 * src, 3);
        }
    }
    std::lock_guard lock(mutex_);
    bitmap_.swap(bmp);
}

std::string StreamStatistics::preview() const {
    std::lock_guard lock(mutex_);
    return bitmap_;
}

Metrics StatisticsCollector::sample(const Counters& c, const SourceConfig& config, Clock::time_point now) {
    Metrics result;
    static_cast<Counters&>(result) = c;
    const auto dt = duration<double>(now - sampled_).count();
    if (dt >= 0.4 || !c.producers) {
        generatedFps_ = dt > 0 && c.producers ? (c.generated - previous_.generated) / dt : 0;
        pushedFps_ = dt > 0 && c.producers ? (c.pushed - previous_.pushed) / dt : 0;
        previous_ = c;
        sampled_ = now;
    }
    result.generatedFps = generatedFps_;
    result.pushedFps = pushedFps_;
    result.rawMiBps = pushedFps_ * config.width * config.height * 3 / (1024 * 1024);
    if (c.dropEvery && c.deadline > now)
        result.remainingMs = std::max<int>(1, duration_cast<milliseconds>(c.deadline - now).count());
    else
        result.dropEvery = 0;
    if (c.lastPush != Clock::time_point{})
        result.lastPushMs = duration_cast<milliseconds>(now - c.lastPush).count();
    return result;
}
