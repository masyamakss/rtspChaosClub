# rtspChaosClub

[![Linux build and playback tests](https://github.com/masyamakss/rtspChaosClub/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/masyamakss/rtspChaosClub/actions/workflows/ci.yml)
[Русская версия](docs/README.ru.md) · [Control API](docs/api.md) · [Playback tests](tests/playback.py)

**A local C++17 lab for testing how video players handle interruptions.** Stream a moving test pattern over RTSP, pause the frame supply for three seconds and watch the player recover. No camera, test footage or external media server required.

![RTSP dashboard showing a source frame and the measured frame rate during two faults](docs/dashboard.png)

*The automated browser test captures this dashboard while FFmpeg is receiving video. The first dip skips every third input frame. The second pauses all input for three seconds. In [this run](https://github.com/masyamakss/rtspChaosClub/actions/runs/49791919762), the source skipped 140 frames and returned to 30 FPS.*

## Run on Ubuntu 24.04

Install the build tools, GStreamer development packages, runtime plugins and a player.

```bash
sudo apt-get update
sudo apt-get install -y build-essential cmake ninja-build pkg-config python3 ffmpeg \
  libjsoncpp-dev libgstrtspserver-1.0-dev libgstreamer-plugins-base1.0-dev \
  gstreamer1.0-plugins-base gstreamer1.0-plugins-good \
  gstreamer1.0-plugins-bad gstreamer1.0-plugins-ugly
git clone https://github.com/masyamakss/rtspChaosClub.git
cd rtspChaosClub
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 2
./build/rtspChaosClub --demo
```

Open [the dashboard](http://127.0.0.1:47774/) and start a player in another terminal.

```bash
ffplay -rtsp_transport tcp rtsp://127.0.0.1:34345/stream-1
```

1. **Ready** means the URL is mounted. Connecting a player starts the shared H.264 pipeline. The state changes to **Live**.
2. Select **Pause all frames** for **3 sec** and click **Inject fault**. The generated rate stays near 30 FPS while the pushed rate falls to zero. The source resumes automatically. The player's buffer determines the delay you see.
3. Try **Skip every 3rd frame**. At 30 generated FPS, expect about 20 pushes per second. Compare the traces in a separate [monitor tab](http://127.0.0.1:47774/monitor).
4. **Stop** disconnects readers and unmounts the URL. **Start** mounts the same path again. Reopen the player to reconnect. **Delete** removes the source and its counters.

The dashboard is embedded in the binary. For a native window, install `libwebkit2gtk-4.1-dev` and configure with `-DCHAOS_DESKTOP=ON`. The desktop build also accepts `--headless`. Both listeners bind to IPv4 loopback. Use `--http-port 0 --rtsp-port 0` to choose free ports and read the actual addresses from stdout.

## What runs under the hood

- The [software renderer](src/generators/syntheticvideogenerator.cpp) projects a rotating wireframe cube onto a scrolling checkerboard. Four 16:9 sizes range from 320 × 180 to 1920 × 1080.
- A [paced worker](src/streaming/frame_feeder.cpp) feeds BGR frames into a two-buffer GStreamer `appsrc` queue. The pipeline converts to I420, encodes H.264 with x264 and packetizes it as RTP. Clients of the same mount share one pipeline.
- The [controller](src/stream_controller/streamcontroller.cpp) serializes lifecycle changes. RTSP callbacks hold per-mount state. Worker shutdown and media teardown happen outside the mount lock.
- A [snapshot broadcaster](src/infobus/infobus.h) gives each HTTP event stream its own revision cursor. Slow tabs pick up the latest state without growing a backlog.

Faults are applied **before encoding**. Pushed FPS counts frames accepted by `appsrc`. Raw MiB/s is based on BGR size. The preview samples the source. Use a decoder to check received video. Packet loss, wire bitrate and end-to-end latency are outside these counters.

## Verify

```bash
ctest --test-dir build --output-on-failure
```

| Check | What it exercises |
| --- | --- |
| [Core](tests/core.cpp) | Concurrent starts, idempotent stop, source limit, fault timing, frame sizes and independent subscribers |
| [Playback](tests/playback.py) | Three FFmpeg decoders across two RTSP mounts, two SSE readers, timed faults, reconnect, isolation and restart |
| [Browser in CI](tests/dashboard.py) | Chrome, a real FFmpeg receiver, live charts, copy command, synchronized monitor and a 375 px layout |

The [Linux workflow](.github/workflows/ci.yml) runs the browser check separately and saves the dashboard screenshot with the run. The server keeps up to eight sources in memory. It is intended for local experiments on a trusted machine. Settings are reset when it exits.

## Project history

This is a personal engineering project. The [original prototype](https://github.com/masyamakss/rtspChaosClub/tree/5c8d4a804049877062db620e4b847cabfdfb147d) introduced the renderer, GStreamer server and web controls. Later work improved stream lifecycle management and added fault controls, a monitoring dashboard and automated tests.
