#pragma once

#include <atomic>
#include <memory>
#include <thread>
#include <gst/app/gstappsrc.h>

#include "syntheticvideogenerator.h"
#include "stream_statistics.h"

class FrameFeeder {
public:
    FrameFeeder(GstAppSrc*, SourceConfig, std::shared_ptr<StreamStatistics>);
    ~FrameFeeder();
    void stop();

private:
    void run();
    GstAppSrc* source_;
    SourceConfig config_;
    std::shared_ptr<StreamStatistics> stats_;
    std::atomic<bool> done_{false};
    std::once_flag stopped_;
    std::thread thread_;
};
