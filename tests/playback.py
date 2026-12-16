"""Black-box test. All ports are ephemeral, all media stays on loopback."""
import json
import os
import threading
import subprocess as sp
import sys
import time
from contextlib import ExitStack
from urllib.error import HTTPError
from urllib.request import Request, urlopen


def request(path, data=None, expected=200, **headers):
    payload = json.dumps(data).encode() if data is not None else None
    headers.setdefault("Content-Type", "application/json")
    try:
        response = urlopen(Request(base + path, payload, headers), timeout=5)
    except HTTPError as exc:
        response = exc
    with response:
        raw = response.read()
        assert response.status == expected, (path, response.status, raw[:200])
        if response.headers.get_content_type() == "application/json":
            return json.loads(raw)
        return raw


def wait_for(predicate, timeout=6):
    until = time.monotonic() + timeout
    while time.monotonic() < until:
        value = predicate()
        if value:
            return value
        time.sleep(0.06)
    raise AssertionError(f"Timeout: {predicate}")


def next_state(events, state):
    for line in events:
        if line.startswith(b"data: "):
            rows = json.loads(line[6:])["streams"]
            if rows and rows[0]["state"] == state:
                return rows[0]
    raise AssertionError("Unexpected SSE disconnect")


def decoder(url, frames=0):
    args = ["ffmpeg", "-nostdin", "-loglevel", "error", "-rtsp_transport", "tcp",
            "-threads", "1", "-analyzeduration", "200000", "-probesize", "32768", "-i", url,
            "-map", "0:v:0", "-threads", "1"]
    if frames:
        args += ["-frames:v", str(frames)]
    return args + ["-f", "framemd5", "-"]


class Player:
    """Drain framemd5 continuously so the test cannot backpressure a player."""

    def __init__(self, stack, url):
        self.process = sp.Popen(decoder(url), stdout=sp.PIPE)
        stack.callback(stop, self.process)
        self.received = threading.Event()
        self.reader = threading.Thread(target=self.consume, daemon=True)
        self.reader.start()
        self.next_frame()

    def consume(self):
        for line in self.process.stdout:
            if line.startswith(b"0,") and b"86400," in line:  # 320x180, I420
                self.received.set()

    def next_frame(self):
        self.received.clear()
        if not self.received.wait(8):
            raise AssertionError(("No fresh decoded 320x180 frame", self.process.poll(),
                                  request("/api/sources")))

    def disconnected(self):
        self.process.wait(timeout=5)
        self.reader.join(timeout=1)
        assert not self.reader.is_alive()


def cannot_open(url):
    result = sp.run(decoder(url, 1), capture_output=True, timeout=6)
    assert result.returncode and b"404" in result.stderr, result.stderr


def stop(process):
    if process.poll() is None:
        if process.args[0] == "ffmpeg":
            process.kill()  # cleanup only if a preceding assertion failed
            process.wait()
            return
        process.terminate()
        try:
            process.wait(6)
        except sp.TimeoutExpired:
            process.kill()
            process.wait()
            raise


def test():
    assert request("/api/health")["ok"]
    assert b"rtspChaosClub" in request("/")
    assert request("/api/sources")["streams"] == []
    request("/api/sources", {"mode": "fileMode"}, 400)
    request("/api/sources", {"resolution": "9" * 150 + "x180"}, 400)
    request("/api/sources", {"cubeSpeed": False}, 400)
    request("/api/sources", {"start": 2}, 400)
    request("/api/sources", {}, 403, Origin="https://example.org")
    request("/api/sources", {}, 415, **{"Content-Type": "text/plain"})
    request("/api/source/start", {"streamId": -1}, 400)
    with ExitStack() as stack:
        tabs = [stack.enter_context(urlopen(base + "/api/events", timeout=5)) for _ in range(2)]
        source = request("/api/sources", {"resolution": "320x180"}, 201)
        url = source["url"]
        control = {"streamId": source["streamId"]}

        def action(name, status=200, **fields):
            return request("/api/source/" + name, {**control, **fields}, status)

        def metrics():
            return request("/api/sources")["streams"][0]

        for tab in tabs:
            assert next_state(tab, "stopped")["url"] == url
        assert request("/api/preview/1").startswith(b"BM")
        action("start")
        action("start")
        for tab in tabs:
            next_state(tab, "ready")
        action("fault", 409, durationMs=1000)
        action("fault", 400, durationMs=30001)
        players = [Player(stack, url) for _ in range(2)]
        for tab in tabs:
            next_state(tab, "live")
        sibling = request("/api/sources", {"resolution": "320x180", "start": True}, 201)
        other = Player(stack, sibling["url"])
        action("fault", durationMs=1500)
        wait_for(lambda: metrics()["skipped"] >= 5)
        paused = metrics()
        assert paused["state"] == "fault", paused
        time.sleep(0.25)
        assert metrics()["pushed"] == paused["pushed"]
        wait_for(lambda: metrics()["pushed"] > paused["pushed"] + 3)
        assert metrics()["state"] == "live"
        for player in players:
            player.next_frame()
        action("fault", every=3, durationMs=3000)
        baseline = metrics()
        wait_for(lambda: metrics()["skipped"] > baseline["skipped"] + 2)
        assert metrics()["pushed"] > baseline["pushed"]
        action("fault", durationMs=0)
        action("stop")
        for player in players:
            player.disconnected()
        action("stop")
        cannot_open(url)
        action("start")
        again = Player(stack, url)
        action("delete")
        again.disconnected()
        cannot_open(url)
        action("start", 404)
        # Unmounting stream 1 must leave stream 2 and its TCP session alone.
        other.next_frame()
        request("/api/source/delete", {"streamId": sibling["streamId"]})
        other.disconnected()
        assert request("/api/sources")["streams"] == []
        print("Two mounts, three decoders, two event streams, timed faults and isolation passed")

    # A finite player sends TEARDOWN. Verify that a new player can start on
    # the same mount without an explicit HTTP stop/start cycle.
    fresh = request("/api/sources", {"start": True, "resolution": "320x180"}, 201)
    for _ in range(2):
        sample = sp.run(decoder(fresh["url"], 6), capture_output=True, timeout=8, check=True)
        assert sum(line.startswith(b"0,") for line in sample.stdout.splitlines()) == 6
        wait_for(lambda: request("/api/sources")["streams"][0]["state"] == "ready")
    print("Clean RTSP disconnect and reconnect passed")


if __name__ == "__main__":
    server = sp.Popen([sys.argv[1], "--headless", "--http-port", "0", "--rtsp-port", "0"],
                      stdout=sp.PIPE, text=True, env={**os.environ, "G_DEBUG": "fatal-criticals", "GST_DEBUG": "rtsp*:3"})
    try:
        line = server.stdout.readline().strip()
        assert line.startswith("Dashboard http://127.0.0.1:"), line
        base = line.split()[1]
        test()
    finally:
        stop(server)
    assert server.returncode == 0, server.returncode
