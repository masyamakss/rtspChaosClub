#include "application.h"

#include <charconv>
#include <iostream>
#include <stdexcept>
#include <string_view>

int main(int argc, char** argv) try {
    Options opts;
    for (int i = 1; i < argc; ++i) {
        std::string_view arg(argv[i]);
        if (arg == "--help") {
            std::cout << "rtspChaosClub [--headless] [--demo] [--http-port N] [--rtsp-port N]\n"
                         "Loopback only. Port 0 selects a free port. --demo mounts /stream-1.\n";
            return 0;
        }
        if (arg == "--demo") opts.demo = true;
        else if (arg == "--headless") opts.headless = true;
        else if ((arg == "--http-port" || arg == "--rtsp-port") && i + 1 < argc) {
            const std::string_view input(argv[++i]);
            int port = -1;
            const auto result = std::from_chars(input.begin(), input.end(), port);
            if (result.ec != std::errc{} || result.ptr != input.end() || port < 0 || port > 65535)
                throw std::invalid_argument("Port must be 0..65535");
            (arg == "--http-port" ? opts.httpPort : opts.rtspPort) = port;
        } else throw std::invalid_argument("Invalid argument. Use --help");
    }
    return run(opts);
} catch (const std::exception& e) {
    std::cerr << "rtspChaosClub: " << e.what() << '\n';
    return 1;
}
