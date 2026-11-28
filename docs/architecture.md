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
- `ui/screen.*`: the only normal screen.
- `main.cpp`: Wi-Fi, NTP, refresh scheduling and partial redraw ticks.

## Clock rendering invariant

The previous implementation measured one glyph with `textWidth("0")` and split `HH`, `:`, `MM` into independent text draws. The new renderer does not use smooth-font metrics for time.

- Each digit owns a fixed `42 x 58` cell.
- Each glyph is a hard-coded 5x7 bitmap scaled by 7.
- The colon occupies a separate column between the two digit pairs.
- A minute change repaints only digits whose value changed.
- `verify_clock.py` checks all `00:00..23:59` minute transitions and rejects slot overlap.

No time slot overlaps the colon or another digit cell.

## Refresh policy

- Time check: once per second.
- Full screen draw: boot or settings change.
- Clock partial draw: only changed digit cells and the date.
- Beszel fetch: 10-600 seconds according to settings, default 30 seconds.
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
