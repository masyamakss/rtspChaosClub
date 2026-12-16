#include "streamcontroller.h"
#include "syntheticvideogenerator.h"

StreamController::~StreamController() {
    for (auto& pair : sources_) unmount(pair.second);
}

StreamController::Source& StreamController::find(StreamId id) {
    auto it = sources_.find(id);
    if (it == sources_.end()) throw ControlError(404, "Unknown stream");
    return it->second;
}

void StreamController::mount(Source& s) {
    if (s.mounted) return;
    transport_.mount(s.path, s.config, s.stats);
    s.mounted = true;
}

void StreamController::unmount(Source& s) {
    if (!s.mounted) return;
    transport_.unmount(s.path);
    s.stats->clearFault();
    s.mounted = false;
}

StreamId StreamController::create(SourceConfig config, bool startNow) {
    if ((config.width != 320 && config.width != 640 && config.width != 1280 && config.width != 1920)
        || config.height != config.width * 9 / 16)
        throw ControlError(400, "Use 320x180, 640x360, 1280x720 or 1920x1080");
    if (!(config.cubeSpeed >= 0 && config.cubeSpeed <= 100 &&
          config.backgroundSpeed >= 0 && config.backgroundSpeed <= 100))
        throw ControlError(400, "Speeds must be between 0 and 100");

    std::lock_guard lock(mutex_);
    if (sources_.size() >= limit) throw ControlError(409, "Eight sources already exist");
    const auto id = next_++;
    Source source{config, "/stream-" + std::to_string(id)};
    SyntheticVideoGenerator generator(config);
    std::vector<std::uint8_t> frame;
    generator.generateFrame(frame, 0);
    source.stats->savePreview(config, frame);
    auto& saved = sources_.emplace(id, std::move(source)).first->second;
    try {
        if (startNow) mount(saved);
    } catch (...) {
        sources_.erase(id);
        throw;
    }
    return id;
}

void StreamController::start(StreamId id) {
    std::lock_guard lock(mutex_);
    mount(find(id));
}

void StreamController::stop(StreamId id) {
    std::lock_guard lock(mutex_);
    unmount(find(id));
}

void StreamController::remove(StreamId id) {
    std::lock_guard lock(mutex_);
    unmount(find(id));
    sources_.erase(id);
}

void StreamController::inject(StreamId id, int durationMs, int every) {
    if (durationMs < 0 || durationMs > 30000 || every < 1 || every > 120)
        throw ControlError(400, "durationMs must be 0..30000 and every 1..120");
    std::lock_guard lock(mutex_);
    auto& s = find(id);
    if (!durationMs) return s.stats->clearFault();
    if (!s.mounted || !s.stats->inject(durationMs, every, Clock::now()))
        throw ControlError(409, "Connect a player and wait for the first frame");
}

std::string StreamController::preview(StreamId id) {
    std::lock_guard lock(mutex_);
    return find(id).stats->preview();
}

std::vector<SourceView> StreamController::snapshot() {
    std::lock_guard lock(mutex_);
    std::vector<SourceView> result;
    result.reserve(sources_.size());
    const auto address = "rtsp://127.0.0.1:" + std::to_string(port());
    for (auto& [id, s] : sources_) {
        const auto counts = s.stats->snapshot();
        result.push_back({id, s.config, address + s.path, s.mounted,
                          s.collector.sample(counts, s.config, Clock::now())});
    }
    return result;
}
