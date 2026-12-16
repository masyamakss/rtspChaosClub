#pragma once

#include <map>
#include <memory>
#include <stdexcept>
#include <vector>

#include "statistics_collector.h"

class Transport {
public:
    virtual ~Transport() = default;
    virtual void mount(const std::string&, const SourceConfig&, std::shared_ptr<StreamStatistics>) = 0;
    virtual void unmount(const std::string&) = 0;
    virtual int port() const = 0;
};

struct ControlError : std::runtime_error {
    int status;
    ControlError(int code, const char* message) : std::runtime_error(message), status(code) {}
};

struct SourceView {
    StreamId id;
    SourceConfig config;
    std::string url;
    bool mounted;
    Metrics metrics;
};

// Serializes lifecycle changes. Media callbacks only see shared StreamStatistics.
class StreamController {
public:
    explicit StreamController(Transport& transport) : transport_(transport) {}
    ~StreamController();
    StreamId create(SourceConfig config, bool start = false);
    void start(StreamId);
    void stop(StreamId);
    void remove(StreamId);
    void inject(StreamId, int durationMs, int every);
    std::vector<SourceView> snapshot();
    std::string preview(StreamId);
    int port() const { return transport_.port(); }
    static constexpr unsigned limit = 8;
private:
    struct Source {
        SourceConfig config;
        std::string path;
        bool mounted = false;
        std::shared_ptr<StreamStatistics> stats = std::make_shared<StreamStatistics>();
        StatisticsCollector collector{};
    };
    Source& find(StreamId);
    void mount(Source&);
    void unmount(Source&);
    std::mutex mutex_;
    StreamId next_ = 1;
    std::map<StreamId, Source> sources_;
    Transport& transport_;
};
