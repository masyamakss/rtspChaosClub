#include "webserver.h"
#include "embeddedresources.h"

#include <algorithm>
#include <charconv>
#include <json/json.h>
#include <sstream>

using httplib::Request;
using httplib::Response;

namespace {
std::string encode(const Json::Value& value) {
    Json::StreamWriterBuilder writer;
    writer["indentation"] = "";
    writer["precision"] = 6;
    return Json::writeString(writer, value);
}

void error(Response& res, int code, const std::string& message) {
    Json::Value body;
    body["error"] = message;
    res.status = code;
    res.set_content(encode(body), "application/json");
}

Json::Value parse(const Request& req) {
    auto type = req.get_header_value("Content-Type");
    if (type.substr(0, type.find(';')) != "application/json")
        throw ControlError(415, "Send application/json");
    Json::CharReaderBuilder reader;
    Json::CharReaderBuilder::strictMode(&reader.settings_);
    reader["stackLimit"] = 16;
    std::istringstream input(req.body);
    Json::Value obj;
    std::string errors;
    if (!Json::parseFromStream(reader, input, &obj, &errors) || !obj.isObject())
        throw ControlError(400, "Expected one JSON object");
    return obj;
}

void fields(const Json::Value& obj, std::initializer_list<std::string> valid) {
    for (const auto& key : obj.getMemberNames())
        if (std::find(valid.begin(), valid.end(), key) == valid.end())
            throw ControlError(400, "Unexpected field");
}

int integer(const Json::Value& value) {
    if (!value.isInt() || value.type() == Json::realValue)
        throw ControlError(400, "Expected an integer");
    return value.asInt();
}

SourceConfig configuration(const Json::Value& obj) {
    fields(obj, {"mode", "resolution", "cubeSpeed", "backgroundSpeed", "start"});
    if (obj.get("mode", "synthMode") != "synthMode")
        throw ControlError(400, "Only synthetic sources are supported");
    SourceConfig c;
    const auto resolution = obj.get("resolution", c.resolution());
    if (!resolution.isString()) throw ControlError(400, "Expected a resolution string");
    for (int w : {320, 640, 1280, 1920}) {
        c.width = w;
        c.height = w * 9 / 16;
        if (resolution.asString() == c.resolution()) break;
    }
    if (resolution.asString() != c.resolution()) throw ControlError(400, "Unsupported resolution");
    const auto cube = obj.get("cubeSpeed", c.cubeSpeed);
    const auto background = obj.get("backgroundSpeed", c.backgroundSpeed);
    if (!cube.isNumeric() || !background.isNumeric() || !obj.get("start", false).isBool())
        throw ControlError(400, "Expected numeric speeds and a boolean start flag");
    c.cubeSpeed = cube.asDouble();
    c.backgroundSpeed = background.asDouble();
    return c;
}

Json::Value describe(const SourceView& source) {
    Json::Value out;
    const auto& m = source.metrics;
    out["streamId"] = Json::UInt64(source.id);
    out["url"] = source.url;
    out["resolution"] = source.config.resolution();
    out["cubeSpeed"] = source.config.cubeSpeed;
    out["backgroundSpeed"] = source.config.backgroundSpeed;
    out["mounted"] = source.mounted;
    out["state"] = !source.mounted ? "stopped" : !m.producers ? "ready" :
                   m.dropEvery ? "fault" : "live";
    out["generated"] = Json::UInt64(m.generated);
    out["pushed"] = Json::UInt64(m.pushed);
    out["skipped"] = Json::UInt64(m.skipped);
    out["failed"] = Json::UInt64(m.failed);
    out["generatedFps"] = m.generatedFps;
    out["pushedFps"] = m.pushedFps;
    out["rawMiBps"] = m.rawMiBps;
    out["lastPushMs"] = Json::Int64(m.lastPushMs);
    out["remainingMs"] = m.remainingMs;
    out["every"] = m.dropEvery;
    return out;
}
} // namespace

WebServer::WebServer(StreamController& controller, int port) : controller_(controller), port_(port) {
    server_.new_task_queue = [] { return new httplib::ThreadPool(12, 12, 64); };
    server_.set_payload_max_length(4096);
    server_.set_write_timeout(3);
    server_.set_read_timeout(3);
    server_.set_default_headers({{"Cache-Control", "no-store"}, {"X-Content-Type-Options", "nosniff"},
        {"Content-Security-Policy", "default-src 'self'; frame-ancestors 'none'; base-uri 'none'"}});
    routes();
    if (port == 0) port_ = server_.bind_to_any_port("127.0.0.1");
    else if (!server_.bind_to_port("127.0.0.1", port)) port_ = -1;
    if (port_ <= 0) throw std::runtime_error("Cannot bind HTTP port " + std::to_string(port));
    publish();
    listener_ = std::thread([this] { server_.listen_after_bind(); });
    server_.wait_until_ready();
    sampler_ = std::thread([this] {
        while (!done_) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            publish();
        }
    });
}

WebServer::~WebServer() {
    done_ = true;
    events_.close();
    server_.stop();
    listener_.join();
    sampler_.join();
}

std::string WebServer::url() const {
    return "http://127.0.0.1:" + std::to_string(port_);
}

std::string WebServer::snapshot() {
    Json::Value body;
    body["rtspPort"] = controller_.port();
    body["limit"] = StreamController::limit;
    body["streams"] = Json::arrayValue;
    for (const auto& source : controller_.snapshot()) body["streams"].append(describe(source));
    return encode(body);
}

void WebServer::publish() {
    std::lock_guard lock(publishMutex_);
    events_.publish("event: statistics-updated\ndata: " + snapshot() + "\n\n");
}

void WebServer::routes() {
    server_.set_exception_handler([](const Request&, Response& res, std::exception_ptr ex) {
        try { std::rethrow_exception(ex); }
        catch (const ControlError& e) { error(res, e.status, e.what()); }
        catch (...) { error(res, 500, "Internal server error"); }
    });
    server_.set_pre_routing_handler([this](const Request& req, Response& res) {
        using Result = httplib::Server::HandlerResponse;
        const auto host = req.get_header_value("Host");
        if ((host != "127.0.0.1:" + std::to_string(port_) && host != "localhost:" + std::to_string(port_))
            || (req.has_header("Origin") && req.get_header_value("Origin") != "http://" + host)) {
            error(res, 403, "Use the local dashboard origin");
            return Result::Handled;
        }
        return Result::Unhandled;
    });

    auto asset = [this](const char* path, const char* file, const char* type) {
        server_.Get(path, [file, type](const Request&, Response& res) {
            res.set_content(EmbeddedResources::loadText(std::string("resources/web/") + file), type);
        });
    };
    asset("/", "index.html", "text/html; charset=utf-8");
    asset("/monitor", "index.html", "text/html; charset=utf-8");
    asset("/app\\.js", "app.js", "text/javascript");
    asset("/styles\\.css", "styles.css", "text/css");

    server_.Get("/api/health", [](const Request&, Response& res) {
        res.set_content(R"({"ok":true})", "application/json");
    });
    server_.Get("/api/sources", [this](const Request&, Response& res) {
        res.set_content(snapshot(), "application/json");
    });
    server_.Get(R"(/api/preview/([0-9]+))", [this](const Request& req, Response& res) {
        const auto input = req.matches[1].str();
        StreamId id = 0;
        if (std::from_chars(input.data(), input.data() + input.size(), id).ec != std::errc{})
            throw ControlError(400, "Invalid streamId");
        res.set_content(controller_.preview(id), "image/bmp");
    });
    server_.Get("/api/events", [this](const Request&, Response& res) {
        if (subscribers_.fetch_add(1) >= 8) {
            --subscribers_;
            return error(res, 503, "Too many observers");
        }
        res.set_chunked_content_provider("text/event-stream",
            [this, cursor = std::uint64_t{0}](size_t, httplib::DataSink& sink) mutable {
                const auto message = events_.next(cursor);
                if (message.empty()) { sink.done(); return true; }
                return sink.write(message.data(), message.size());
            }, [this](bool) { --subscribers_; });
    });

    server_.Post("/api/(sources|test)", [this](const Request& req, Response& res) {
        const auto obj = parse(req);
        const auto config = configuration(obj);
        const auto id = controller_.create(config, obj.get("start", false).asBool());
        Json::Value body;
        body["streamId"] = Json::UInt64(id);
        body["url"] = "rtsp://127.0.0.1:" + std::to_string(controller_.port()) + "/stream-" + std::to_string(id);
        publish();
        res.status = 201;
        res.set_content(encode(body), "application/json");
    });
    server_.Post("/api/source/(start|stop|delete|fault)", [this](const Request& req, Response& res) {
        const auto obj = parse(req);
        if (!obj["streamId"].isUInt64() || obj["streamId"].type() == Json::realValue || !obj["streamId"].asUInt64())
            throw ControlError(400, "Expected a positive integer streamId");
        const auto id = obj["streamId"].asUInt64();
        const auto action = req.matches[1].str();
        if (action == "fault") {
            fields(obj, {"streamId", "durationMs", "every"});
            controller_.inject(id, integer(obj["durationMs"]), integer(obj.get("every", 1)));
        } else {
            fields(obj, {"streamId"});
            if (action == "start") controller_.start(id);
            if (action == "stop") controller_.stop(id);
            if (action == "delete") controller_.remove(id);
        }
        publish();
        res.set_content(R"({"ok":true})", "application/json");
    });
}
