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
- `ui/screen.*` draws the VT323-86 clock, month and day, and CPU/LOAD/RAM/NET/PING lamp array.
- `main.cpp`: Wi-Fi, NTP, refresh scheduling and partial redraw ticks.

## Clock rendering invariant

Time uses the upstream `VT323-86` VLW font. A small built-in digit renderer is retained only as a migration fallback when the new LittleFS has not yet been uploaded.

- The complete time rectangle is cleared on a minute change.
- Hours and minutes use VT323-86. The colon is two red squares that toggle at each second boundary.
- UTC timestamps are converted with the configured offset before the clock and night brightness schedule use them.
- `verify_clock.py` checks glyph bounds. `panel_test.cpp` checks the lamp layout and night schedule.

## Refresh policy

- Display tick runs every 50 ms. Animated lamps and the colon redraw only when their color changes.
- Full screen draw runs at boot. A minute or date change redraws the clock rectangle.
- Beszel fetch: 10-600 seconds according to settings, default 30 seconds.
- Snapshot schema 2 supplies all devices plus ICMP/TCP monitor summaries.
- Stale data keeps the last snapshot and turns the footer yellow.
- Wi-Fi disconnection turns the footer gray while the clock continues running.

## Security boundary

- The Bridge binds to `192.168.1.1:8092`, not `0.0.0.0`.
- It is not routed through Cloudflare Tunnel or Access.
- Web and OTA authentication use `admin` and the configured management password. A fresh filesystem uses the factory password displayed on the setup screen. The WPA2 setup AP always uses the factory password.
- The Beszel identity must have role `readonly` and only the required systems shared.
- The Bridge `.env` stays on the router with mode `0600`.
- Device exports may include Wi-Fi credentials and the custom management password. Store backups privately.
- Firmware accepts only `http://` bridge URLs and does not implement Beszel authentication.
