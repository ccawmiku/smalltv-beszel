#!/usr/bin/env python3
"""Static safety checks that guard the security/redraw regressions."""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FIRMWARE = ROOT / 'src'


def read(path):
    return (FIRMWARE / path).read_text(encoding='utf-8')


screen = read('ui/screen.cpp')
assert 'tft.fillRect(TIME_X, TIME_Y, TIME_W, TIME_H, Theme::BG);' in screen
assert 'Display::useFont("VT323-86")' in screen
assert 'paintDeviceGroups(snapshot, nowMs);' in screen
tick = screen.split('void Screen::tick(', 1)[1]
assert 'Display::clear()' not in tick and 'tft.fillScreen(' not in tick

beszel = read('data/beszel.cpp')
assert 'if (!isfinite(f) || f < 0) return -1;' in beszel
assert 'if (f < 0) f = 0;' not in beszel
assert 'contentLength > MAX_BRIDGE_BYTES' in beszel
assert 'MAX_BRIDGE_BYTES = 8192' in beszel
assert 'bridge size rejected' in beszel

web = read('core/web.cpp')
assert 'server.authenticate(WEB_USER, mainDevicePassword())' in web
assert 'updater.setup(&server, "/update", WEB_USER, mainDevicePassword())' in web
for route in ('/api/state', '/api/settings', '/api/export', '/api/import', '/api/reboot'):
    assert route in web
assert 'Never stream the raw config file' in web

storage = read('core/storage.cpp')
assert 'strcmp(schema, "smalltv-beszel/1") != 0' in storage
assert 'Old glimmer configurations are never imported' in storage

main = read('main.cpp')
assert 'WiFi.softAP(mainSetupApSsid(), mainDevicePassword());' in main
assert 'mainDevicePassword' in main

print('security/redraw guards: passed')
