#pragma once

#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>

// One conflated snapshot, an independent revision cursor per subscriber.
// A slow tab can miss intervals but never consumes another tab's updates.
class InfoBus {
public:
    void publish(std::string data) {
        std::lock_guard lock(mutex_);
        latest_ = std::move(data);
        ++revision_;
        changed_.notify_all();
    }

    std::string next(std::uint64_t& cursor) {
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [&]{ return closed_ || revision_ != cursor; });
        if (closed_) return {};
        cursor = revision_;
        return latest_;
    }

    void close() {
        std::lock_guard lock(mutex_);
        closed_ = true;
        changed_.notify_all();
    }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    std::uint64_t revision_ = 0;
    bool closed_ = false;
    std::string latest_;
};
