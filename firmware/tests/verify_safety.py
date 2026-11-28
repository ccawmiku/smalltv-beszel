#!/usr/bin/env python3
"""Static safety checks that guard the security/redraw regressions."""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FIRMWARE = ROOT / 'src'


def read(path):
    return (FIRMWARE / path).read_text(encoding='utf-8')


screen = read('ui/screen.cpp')
assert 'tft.fillRect(0, 6, 145, 14, Theme::BG);' in screen
assert 'tft.fillRect(SCREEN_W - 86, 5, 80, 16, Theme::BG);' in screen
assert 145 <= 240 - 86, 'date clear must not cover link status'

beszel = read('data/beszel.cpp')
assert 'if (f < 0) return -1;' in beszel
assert 'if (f < 0) f = 0;' not in beszel
assert 'contentLength > 2048' in beszel
assert 'bridge size rejected' in beszel

web = read('core/web.cpp')
assert 'server.authenticate(WEB_USER, mainDevicePassword())' in web
assert 'updater.setup(&server, "/update", WEB_USER, mainDevicePassword())' in web
for route in ('/api/state', '/api/settings', '/api/export', '/api/import', '/api/reboot'):
    assert route in web
assert 'Never stream the raw config file' in web

storage = read('core/storage.cpp')
assert 'schema[0] == 0' in storage
assert 'One-time migration path' in storage
assert 'strcmp(schema, "smalltv-beszel/1") != 0' in storage

main = read('main.cpp')
assert 'WiFi.softAP(mainSetupApSsid(), mainDevicePassword());' in main
assert 'mainDevicePassword' in main

print('security/redraw guards: passed')
