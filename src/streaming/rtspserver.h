#pragma once

#include <atomic>
#include <thread>
#include <gst/rtsp-server/rtsp-server.h>

#include "streamcontroller.h"

class RtspServer final : public Transport {
public:
    explicit RtspServer(int port);
    ~RtspServer() override;

    void mount(const std::string&, const SourceConfig&, std::shared_ptr<StreamStatistics>) override;
    void unmount(const std::string&) override;
    int port() const override;

private:
    struct Mount;
    static void configure(GstRTSPMediaFactory*, GstRTSPMedia*, gpointer);

    GstRTSPServer* server_ = nullptr;
    GstRTSPMountPoints* mounts_ = nullptr;
    GMainContext* context_ = nullptr;
    std::atomic<bool> done_{false};
    std::thread thread_;
    std::map<std::string, std::shared_ptr<Mount>> active_;
};
