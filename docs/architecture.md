# SmallTV Beszel architecture

## Runtime topology

```text
SmallTV-Ultra ESP8266
  |  HTTP, same LAN only
  v
smalltv-beszel-bridge
  |  PocketBase login + systems records
  v
Beszel Hub
```

The display never owns Beszel credentials. The bridge keeps the login token in memory, caches a tiny snapshot, and exposes only:

- `GET /healthz`
- `GET /v1/snapshot`

## Firmware modules

- `core/display.*`: TFT_eSPI, splash, setup, OTA and shared fonts.
- `core/storage.*`: `smalltv-beszel/1` settings schema in LittleFS.
- `core/web.*`: Chinese settings UI, backup/restore and web OTA.
- `data/beszel.*`: HTTP bridge client and compact fixed-size host model.
- `ui/screen.*`: the only normal screen: VT323-86 time plus uniform-square DEV/LOAD/RAM/ICMP/TCP groups.
- `main.cpp`: Wi-Fi, NTP, refresh scheduling and partial redraw ticks.

## Clock rendering invariant

Time uses the upstream `VT323-86` VLW font. A small built-in digit renderer is retained only as a migration fallback when the new LittleFS has not yet been uploaded.

- The complete time rectangle is cleared on a minute change.
- Hours, colon and minutes are rendered from the same VT323-86 metrics after the clear.
- No cached per-glyph geometry is used.
- `verify_clock.py` guards the joint-rectangle clock and uniform square layout.

## Refresh policy

- Time check: once per second.
- Full screen draw: boot or settings change.
- Clock partial draw: only changed digit cells and the date.
- Beszel fetch: 10-600 seconds according to settings, default 30 seconds.
- Snapshot schema 2 supplies all devices plus ICMP/TCP monitor summaries.
- Stale data: preserve last hosts, set `fresh=false`, show `STALE`.
- Offline: show `OFFLINE`, keep the clock running.

## Security boundary

- The Bridge binds to `192.168.1.1:8092`, not `0.0.0.0`.
- It is not routed through Cloudflare Tunnel or Access.
- The device web UI, OTA endpoint and WPA2 setup AP use Basic/WPA authentication. Username is `admin`; password is derived from the factory MAC and shown on the setup screen.
- The Beszel identity must have role `readonly` and only the required systems shared.
- The Bridge `.env` stays on the router with mode `0600`.
- Device exports contain Wi-Fi credentials; treat backups as secrets.
- Firmware accepts only `http://` bridge URLs and does not implement Beszel authentication.
