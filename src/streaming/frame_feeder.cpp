#include "frame_feeder.h"

using namespace std::chrono;

FrameFeeder::FrameFeeder(GstAppSrc* source, SourceConfig config, std::shared_ptr<StreamStatistics> stats)
    : source_(source), config_(config), stats_(std::move(stats)), thread_(&FrameFeeder::run, this) {}

FrameFeeder::~FrameFeeder() {
    stop();
    gst_object_unref(source_);
}

void FrameFeeder::stop() {
    std::call_once(stopped_, [&] {
        done_ = true;
        thread_.join();
        gst_app_src_end_of_stream(source_);
    });
}

void FrameFeeder::run() {
    SyntheticVideoGenerator generator(config_);
    std::vector<std::uint8_t> pixels;
    constexpr auto period = nanoseconds(GST_SECOND / 30);
    auto previous = Clock::now();
    auto next = previous;
    auto previewAt = previous;
    stats_->connected();
    while (!done_) {
        const auto now = Clock::now();
        generator.generateFrame(pixels, duration<double>(now - previous).count());
        previous = now;
        if (!stats_->shouldSkip(now)) {
            auto* buffer = gst_buffer_new_allocate(nullptr, pixels.size(), nullptr);
            if (!buffer) {
                stats_->record(false, now);
                break;
            }
            gst_buffer_fill(buffer, 0, pixels.data(), pixels.size());
            GST_BUFFER_DURATION(buffer) = period.count();
            // appsrc timestamps in running time. A fault leaves a real timestamp gap.
            const auto result = gst_app_src_push_buffer(source_, buffer);
            stats_->record(result == GST_FLOW_OK, Clock::now());
            if (result != GST_FLOW_OK) break;
            if (now >= previewAt) {
                stats_->savePreview(config_, pixels);
                previewAt = now + milliseconds(450);
            }
        }
        next += period;
        if (next < Clock::now()) next = Clock::now();
        std::this_thread::sleep_until(next);
    }
    stats_->disconnected();
}
