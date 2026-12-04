# Bridge API contract

Schema 2 is the current device contract. Top-level `ts`, `fresh`, and `hosts` remain for v0.1 compatibility.

## `GET /v1/snapshot`

```json
{
  "schema": 2,
  "ts": 1790000000,
  "fresh": true,
  "devices": {
    "total": 6,
    "online": 6,
    "warn": 0,
    "offline": 0,
    "items": [{"s": 0, "l": 1, "r": 1, "c": 34, "b": 42000}]
  },
  "network": {
    "icmp": [{"loss": 0.83, "latency": 45, "ok": true, "v": 1}],
    "tcp": [{"loss": 1.61, "latency": 53, "ok": true, "v": 1}]
  },
  "hosts": []
}
```

- `s`: device status `0` up, `1` pending, `2` down, `3` unknown/paused.
- `l`: maximum of CPU, RAM and disk usage. Yellow starts at 80% and red at 90%.
- `r`: RAM level uses yellow at 65% and red at 90%.
- `c`: CPU percent. `b`: combined network send and receive rate in bytes per second.
- `loss`: `loss1h` percent; `-1` if unavailable.
- `latency`: rounded millisecond value from Beszel `res`; `-1` if unavailable.
- `v`: combined probe severity, used for one lamp per monitor record.
- `hosts`: legacy compatibility only, capped at two.
- The response is capped at 8192 bytes and always has an explicit Content-Length.

See `bridge/API.md` for parser and failure semantics.
