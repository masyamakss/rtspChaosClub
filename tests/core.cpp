#include "streamcontroller.h"
#include "syntheticvideogenerator.h"
#include "infobus.h"

#include <future>
#include <iostream>

using namespace std::chrono_literals;

#define CHECK(expr) do { if (!(expr)) throw std::logic_error(#expr); } while (false)

struct Fake : Transport {
    int mounts = 0;
    int stops = 0;
    int port() const override { return 1234; }
    void mount(const std::string&, const SourceConfig&, std::shared_ptr<StreamStatistics>) override {
        ++mounts;
    }
    void unmount(const std::string&) override { ++stops; }
};

template<class Operation>
void expectError(int code, Operation op) {
    try { op(); }
    catch (const ControlError& e) { CHECK(e.status == code); return; }
    throw std::logic_error("Expected a control error");
}

void lifecycle() {
    Fake backend;
    {
        StreamController lab(backend);
        expectError(400, [&]{ lab.create({321, 180}); });
        expectError(400, [&]{ lab.create({640, 360, -1}); });
        auto id = lab.create({});
        CHECK(lab.preview(id).substr(0, 2) == "BM");
        CHECK(!lab.snapshot().front().mounted);
        std::vector<std::future<void>> tasks;
        for (int i = 0; i < 12; ++i)
            tasks.push_back(std::async(std::launch::async, [&]{ lab.start(id); }));
        for (auto& task : tasks) task.get();
        CHECK(backend.mounts == 1);
        CHECK(lab.snapshot().front().url == "rtsp://127.0.0.1:1234/stream-1");
        expectError(409, [&]{ lab.inject(id, 1000, 1); });
        lab.stop(id);
        lab.stop(id);
        lab.start(id);
        lab.remove(id);
        CHECK(backend.mounts == 2 && backend.stops == 2);
        expectError(404, [&]{ lab.start(id); });
        for (unsigned i = 0; i < lab.limit; ++i) lab.create({320, 180}, true);
        expectError(409, [&]{ lab.create({}); });
    }
    CHECK(backend.mounts == backend.stops);
}

void faultSchedule() {
    StreamStatistics stats;
    StatisticsCollector sampler;
    const auto t = Clock::now();
    stats.connected();
    CHECK(!stats.shouldSkip(t));
    stats.record(true, t);
    CHECK(stats.inject(1000, 3, t));
    for (int i = 1; i <= 9; ++i) {
        const auto now = t + i * 100ms;
        CHECK(stats.shouldSkip(now) == (i % 3 == 0));
        if (i % 3) stats.record(true, now);
    }
    CHECK(!stats.shouldSkip(t + 1s));
    stats.record(true, t + 1s);
    const auto sample = sampler.sample(stats.snapshot(), {}, t + 1s);
    CHECK(sample.generated == 11 && sample.skipped == 3 && sample.pushed == 8);
    CHECK(sample.pushedFps > 7.9 && sample.pushedFps <= 8);
    CHECK(!sample.remainingMs && !sample.dropEvery);
    CHECK(stats.inject(2000, 1, t + 1s));
    CHECK(stats.shouldSkip(t + 2s));
    stats.clearFault();
    CHECK(!stats.shouldSkip(t + 2s));
    stats.disconnected();
    CHECK(!stats.inject(2000, 1, t + 2s));
}

void frames() {
    for (int w : {320, 640, 1280, 1920}) {
        SourceConfig config{w, w * 9 / 16};
        SyntheticVideoGenerator generator(config);
        std::vector<std::uint8_t> a, b;
        generator.generateFrame(a, 0);
        generator.generateFrame(b, 0.4);
        CHECK(a.size() == std::size_t(w * config.height * 3) && a != b);
        StreamStatistics stats;
        stats.savePreview(config, a);
        CHECK(stats.preview().size() == 54 + 320 * 180 * 3);
    }
}

void subscribers() {
    InfoBus events;
    std::uint64_t a = 0, b = 0;
    events.publish("one");
    CHECK(events.next(a) == "one" && events.next(b) == "one");
    events.publish("two");
    CHECK(events.next(a) == "two");
    events.publish("three");
    CHECK(events.next(b) == "three");
    auto pending = std::async(std::launch::async, [&]{ return events.next(b); });
    events.close();
    CHECK(pending.get().empty());
}

int main() try {
    lifecycle();
    faultSchedule();
    frames();
    subscribers();
    std::cout << "Lifecycle, timed faults, frames and fan-out passed\n";
} catch (const std::exception& e) {
    std::cerr << "Failed: " << e.what() << '\n';
    return 1;
}
