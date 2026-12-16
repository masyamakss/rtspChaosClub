#include "application.h"
#include "rtspserver.h"
#include "webserver.h"
#ifdef CHAOS_DESKTOP
#include "webviewwindow.h"
#endif

#include <csignal>
#include <iostream>

namespace {
volatile std::sig_atomic_t interrupted = 0;
void interrupt(int) { interrupted = 1; }
}

int run(const Options& opts) {
    std::signal(SIGPIPE, SIG_IGN);
    RtspServer backend(opts.rtspPort);
    StreamController streams(backend);
    if (opts.demo) streams.create({}, true);
    WebServer web(streams, opts.httpPort);
#ifdef CHAOS_DESKTOP
    if (!opts.headless) {
        WebViewWindow window;
        window.openUrl(web.url());
        window.run();
        return 0;
    }
#endif
    std::signal(SIGTERM, interrupt);
    std::signal(SIGINT, interrupt);
    std::cout << "Dashboard " << web.url() << "\nRTSP rtsp://127.0.0.1:" << backend.port()
              << (opts.demo ? "/stream-1" : "") << std::endl;
    while (!interrupted) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    return 0;
}
