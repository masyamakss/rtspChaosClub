#include "rtspserver.h"
#include "frame_feeder.h"

#include <algorithm>
#include <sstream>

namespace {
struct Session {
    Session(GstRTSPMedia* owner, GstAppSrc* src, const SourceConfig& config,
            const std::shared_ptr<StreamStatistics>& stats) : feeder(src, config, stats) {
        g_weak_ref_init(&media, owner);
    }
    ~Session() { g_weak_ref_clear(&media); }

    void close() {
        feeder.stop();
        if (auto* object = g_weak_ref_get(&media)) {
            gst_rtsp_media_unprepare(GST_RTSP_MEDIA(object));
            g_object_unref(object);
        }
    }

    GWeakRef media;
    FrameFeeder feeder;
};

template<class T>
void release(gpointer data, GClosure*) {
    delete static_cast<std::shared_ptr<T>*>(data);
}

void unprepared(GstRTSPMedia*, gpointer data) {
    (*static_cast<std::shared_ptr<Session>*>(data))->feeder.stop();
}

gboolean cleanSessions(gpointer data) {
    auto* pool = gst_rtsp_server_get_session_pool(GST_RTSP_SERVER(data));
    gst_rtsp_session_pool_cleanup(pool);
    g_object_unref(pool);
    return G_SOURCE_CONTINUE;
}

// A TCP reader can otherwise wait indefinitely for the next interleaved RTP
// packet after its pipeline disappears. Inspect referenced snapshots outside
// the server's client-list lock, since close() itself removes a client.
void disconnectReaders(GstRTSPServer* server, const std::string& path) {
    auto* clients = gst_rtsp_server_client_filter(server, nullptr, nullptr);
    for (auto* node = clients; node; node = node->next) {
        auto* client = GST_RTSP_CLIENT(node->data);
        auto* sessions = gst_rtsp_client_session_filter(client, nullptr, nullptr);
        bool usesPath = false;
        for (auto* it = sessions; it; it = it->next) {
            gint matched = 0;
            auto* media = gst_rtsp_session_dup_media(GST_RTSP_SESSION(it->data), path.c_str(), &matched);
            if (media) {
                usesPath |= matched == static_cast<int>(path.size());
                g_object_unref(media);
            }
        }
        g_list_free_full(sessions, g_object_unref);
        if (usesPath) gst_rtsp_client_close(client);
    }
    g_list_free_full(clients, g_object_unref);
}

void checkPlugins() {
    gst_init(nullptr, nullptr);
    for (auto* name : {"appsrc", "videoconvert", "x264enc", "rtph264pay"}) {
        auto* factory = gst_element_factory_find(name);
        if (!factory) throw std::runtime_error(std::string("Missing GStreamer element: ") + name);
        gst_object_unref(factory);
    }
}
} // namespace

// The signal closure keeps the mount alive across remove_factory(). The mount
// only holds weak sessions, so finalized media cannot form an ownership cycle.
struct RtspServer::Mount {
    SourceConfig config;
    std::shared_ptr<StreamStatistics> stats;
    std::mutex mutex;
    bool closed = false;
    std::vector<std::weak_ptr<Session>> sessions;
};

RtspServer::RtspServer(int requested) {
    checkPlugins();
    context_ = g_main_context_new();
    server_ = gst_rtsp_server_new();
    // Separate client dispatch loops prevent a blocking DESCRIBE on one
    // mount from stalling an unrelated client's RTSP control messages.
    auto* pool = gst_rtsp_server_get_thread_pool(server_);
    gst_rtsp_thread_pool_set_max_threads(pool, StreamController::limit);
    g_object_unref(pool);
    gst_rtsp_server_set_address(server_, "127.0.0.1");
    gst_rtsp_server_set_service(server_, std::to_string(requested).c_str());
    if (!gst_rtsp_server_attach(server_, context_)) {
        g_object_unref(server_);
        g_main_context_unref(context_);
        throw std::runtime_error("Cannot bind RTSP port " + std::to_string(requested));
    }
    mounts_ = gst_rtsp_server_get_mount_points(server_);
    auto* timer = g_timeout_source_new_seconds(5);
    g_source_set_callback(timer, cleanSessions, server_, nullptr);
    g_source_attach(timer, context_);
    g_source_unref(timer);
    thread_ = std::thread([this] {
        g_main_context_push_thread_default(context_);
        while (!done_) g_main_context_iteration(context_, TRUE);
        g_main_context_pop_thread_default(context_);
    });
}

int RtspServer::port() const {
    return gst_rtsp_server_get_bound_port(server_);
}

RtspServer::~RtspServer() {
    while (!active_.empty()) unmount(active_.begin()->first);
    done_ = true;
    g_main_context_wakeup(context_);
    thread_.join();
    auto* clients = gst_rtsp_server_client_filter(server_, nullptr, nullptr);
    for (auto* it = clients; it; it = it->next)
        gst_rtsp_client_close(GST_RTSP_CLIENT(it->data));
    g_list_free_full(clients, g_object_unref);
    g_main_context_unref(context_);
    g_object_unref(mounts_);
    g_object_unref(server_);
}

void RtspServer::mount(const std::string& path, const SourceConfig& config,
                       std::shared_ptr<StreamStatistics> stats) {
    auto state = std::make_shared<Mount>();
    state->config = config;
    state->stats = std::move(stats);
    std::ostringstream launch;
    launch << "( appsrc name=source is-live=true format=time do-timestamp=true "
              "block=false max-bytes=0 max-buffers=2 leaky-type=downstream "
              "caps=video/x-raw,format=BGR,width=" << config.width << ",height=" << config.height
           << ",framerate=30/1 ! videoconvert ! video/x-raw,format=I420 ! "
              "x264enc tune=zerolatency speed-preset=ultrafast key-int-max=30 bitrate=2500 ! "
              "rtph264pay name=pay0 pt=96 config-interval=1 )";
    auto* factory = gst_rtsp_media_factory_new();
    gst_rtsp_media_factory_set_shared(factory, TRUE);
    gst_rtsp_media_factory_set_launch(factory, launch.str().c_str());
    g_signal_connect_data(factory, "media-configure", G_CALLBACK(configure),
                          new std::shared_ptr<Mount>(state), release<Mount>, GConnectFlags(0));
    active_.emplace(path, std::move(state));
    gst_rtsp_mount_points_add_factory(mounts_, path.c_str(), factory); // takes ownership
}

void RtspServer::configure(GstRTSPMediaFactory*, GstRTSPMedia* media, gpointer data) {
    auto state = *static_cast<std::shared_ptr<Mount>*>(data);
    auto* pipeline = gst_rtsp_media_get_element(media);
    auto* source = gst_bin_get_by_name(GST_BIN(pipeline), "source");
    gst_object_unref(pipeline);
    if (!source) return;

    std::lock_guard lock(state->mutex);
    if (state->closed) {
        gst_app_src_end_of_stream(GST_APP_SRC(source));
        gst_object_unref(source);
        return;
    }
    auto session = std::make_shared<Session>(media, GST_APP_SRC(source), state->config, state->stats);
    auto& sessions = state->sessions;
    sessions.erase(std::remove_if(sessions.begin(), sessions.end(),
                                  [](const auto& ptr) { return ptr.expired(); }), sessions.end());
    sessions.emplace_back(session);
    g_signal_connect_data(media, "unprepared", G_CALLBACK(unprepared),
                          new std::shared_ptr<Session>(session), release<Session>, GConnectFlags(0));
}

void RtspServer::unmount(const std::string& path) {
    auto it = active_.find(path);
    if (it == active_.end()) return;
    auto state = it->second;
    gst_rtsp_mount_points_remove_factory(mounts_, path.c_str());
    std::vector<std::weak_ptr<Session>> sessions;
    {
        std::lock_guard lock(state->mutex);
        state->closed = true;
        sessions.swap(state->sessions);
    }
    disconnectReaders(server_, path);
    active_.erase(it);
    // unprepare() may synchronously emit "unprepared". Hold no mount lock here.
    for (auto& weak : sessions)
        if (auto session = weak.lock()) session->close();
}
