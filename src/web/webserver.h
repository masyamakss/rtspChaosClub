#pragma once

#include <atomic>
#include <thread>
#include <httplib.h>

#include "infobus.h"
#include "streamcontroller.h"

class WebServer {
public:
    WebServer(StreamController&, int port);
    ~WebServer();
    std::string url() const;
private:
    void routes();
    void publish();
    std::string snapshot();

    StreamController& controller_;
    httplib::Server server_;
    int port_;
    InfoBus events_;
    std::mutex publishMutex_;
    std::atomic<bool> done_{false};
    std::atomic<unsigned> subscribers_{0};
    std::thread listener_;
    std::thread sampler_;
};
