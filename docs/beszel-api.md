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
    "items": [{"s": 0, "l": 1, "r": 1}]
  },
  "network": {
    "icmp": [{"loss": 0.83, "latency": 45, "ok": true}],
    "tcp": [{"loss": 1.61, "latency": 53, "ok": true}]
  },
  "hosts": []
}
```

- `s`: device color level `0` green, `1` yellow, `2` down, `3` unknown/paused.
- `l`: maximum of CPU/MEM/DISK; `0 <60`, `1 60-79`, `2 >=80`, `3` unknown.
- `r`: RAM level with the same thresholds.
- `loss`: `loss1h` percent; `-1` if unavailable.
- `latency`: rounded millisecond value from Beszel `res`; `-1` if unavailable.
- `hosts`: legacy compatibility only, capped at two.
- The response is capped at 8192 bytes and always has an explicit Content-Length.

See `bridge/API.md` for parser and failure semantics.
