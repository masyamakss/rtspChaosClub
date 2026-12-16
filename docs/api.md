# Local control API

[Back to the project](../README.md)

The default base URL is `http://127.0.0.1:47774`. Send JSON objects with `Content-Type: application/json`. The server limits request bodies to 4096 bytes. No external service, credentials or filesystem paths are required.

## Try a timed interruption

Start the server without `--demo` and create the first source.

```bash
base=http://127.0.0.1:47774
curl -sS "$base/api/sources" --json '{"resolution":"640x360","start":true}'
```

The response contains the assigned `streamId` and `url`. Open the URL in another terminal with FFplay. Once the source is live, run the following commands, substituting the returned ID if necessary.

```bash
curl -sS "$base/api/source/fault" --json '{"streamId":1,"durationMs":3000,"every":1}'
curl -sS "$base/api/sources" | python3 -m json.tool
curl -N "$base/api/events"
```

## Endpoints

| Method and path | Request or result |
| --- | --- |
| GET `/api/health` | HTTP listener liveness |
| GET `/api/sources` | Current snapshot with `rtspPort`, `limit` and `streams` |
| POST `/api/sources` | Create a source. Returns HTTP 201 and the ID and URL |
| POST `/api/source/start` | Mount the URL for `{"streamId":1}`. Repeated calls are safe |
| POST `/api/source/stop` | Unmount and close readers. Retain the ID and totals |
| POST `/api/source/delete` | Stop and remove the source. IDs are never reused within a run |
| POST `/api/source/fault` | Require `streamId` and `durationMs`. Optional `every` defaults to 1 |
| GET `/api/preview/1` | 320 × 180 BMP, initial pattern or a recent accepted input frame |
| GET `/api/events` | SSE event `statistics-updated` with a complete snapshot every 500 ms and after changes |

Create accepts `{}` or any subset of the fields below. The legacy `POST /api/test` route also creates a source. Responses and event payloads use the current schema.

| Field | Default | Range |
| --- | --- | --- |
| `resolution` | `640x360` | `320x180`, `640x360`, `1280x720`, `1920x1080` |
| `cubeSpeed` | 1.2 | 0–100 radians per second |
| `backgroundSpeed` | 36 | 0–100 pixels per second |
| `start` | false | Boolean |
| `mode` | `synthMode` | Synthetic generator only |

For faults, `durationMs` ranges from 0 to 30000 and `every` from 1 to 120. Setting the duration to zero cancels the fault. A new fault replaces the previous schedule and resets the skip phase. Timing uses a monotonic clock. The last producer disconnect also clears the fault.

A stream has one of four states, `stopped`, `ready`, `live` or `fault`. A live producer may be preparing media for a client. Counters describe the source and appsrc boundary. `failed` counts rejected pushes, `skipped` counts deliberate omissions, and `lastPushMs` is −1 until the first accepted frame.

Invalid JSON, unknown fields and out-of-range values return 400. An unknown source returns 404. Exceeding eight sources or triggering a fault without an active source returns 409. An unsupported request media type returns 415. The server allows eight simultaneous event subscriptions and returns 503 for additional subscribers. Each subscriber has an independent cursor. Reconnecting receives the latest full state.
