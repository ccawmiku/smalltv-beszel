#!/usr/bin/env python3
"""Static safety checks that guard the security/redraw regressions."""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
FIRMWARE = ROOT / 'src'


def read(path):
    return (FIRMWARE / path).read_text(encoding='utf-8')


screen = read('ui/screen.cpp')
assert 'before ^ after' in screen
assert 'paintDeviceGroups(settings, snapshot, beat, highlight, showCharacter);' in screen
assert 'showCharacter != s_characterShown' in screen
assert 'paintHistory' not in screen and 'sampleHistory' not in screen
assert '1000UL * settings.rotateSec' in screen
assert 'Theme::STATUS_COLORS[s_statusColors[' in screen
palette = read('core/theme.h').split('STATUS_COLORS[] =', 1)[1].split(';', 1)[0]
preview = (ROOT / 'data/web/js/app.js').read_text(encoding='utf-8')
preview_palette = preview.split('const STATUS_PALETTE =', 1)[1].split(';', 1)[0]
colors = re.findall(r'0x[0-9A-Fa-f]{4}', palette)
assert len(colors) == 10 and colors == re.findall(r'0x[0-9A-Fa-f]{4}', preview_palette)
# 整组重绘必须补画 CPU/NET 动态灯，否则这两行会空白
assert 'paintAnimated(snapshot, beat, true);' in screen
# RGB565 PROGMEM 图像必须开启字节交换，否则实机颜色错乱
assert 'tft.setSwapBytes(true);' in screen
# 高亮移动只能局部擦框，不得整块重绘
assert 'eraseHighlight(' in screen
tick = screen.split('void Screen::tick(', 1)[1]
assert 'Display::clear()' not in tick and 'tft.fillScreen(' not in tick

beszel = read('data/beszel.cpp')
assert 'if (!isfinite(f) || f < 0) return -1;' in beszel
assert 'if (f < 0) f = 0;' not in beszel
assert 'contentLength > MAX_BRIDGE_BYTES' in beszel
assert 'MAX_BRIDGE_BYTES = 8192' in beszel
assert 'bridge size rejected' in beszel
assert 'new (std::nothrow) char[contentLength + 1]' in beszel
assert 'stream.readBytes' not in beszel
assert 'const BeszelSnapshot previous' not in beszel
# RAM 读数需要总量，缺失时退回百分比
assert 'ramTotalMb' in beszel
# 保留稳定基线在 HTTP/JSON 分配前先释放字体缓存的行为。
assert 'Display::releaseFont();' in beszel
assert 'getFreeHeap() < 24000' not in beszel
# 数据未变化时不应重置 fetchedAtMs，否则会触发无意义的重绘
main_source = (FIRMWARE / 'main.cpp').read_text(encoding='utf-8')
assert 'Beszel::sameContent(' in main_source
assert 'g_snapshot = next;' in main_source

web = read('core/web.cpp')
assert 'server.authenticate(' not in web
assert 'requestAuthentication(' not in web
assert 'updater.setup(&server, "/update");' in web
settings_response = web.split('static void settingsDoc(', 1)[1].split('static void handleState()', 1)[0]
assert 'webPassword' not in settings_response and 'web_password' not in settings_response
for route in ('/api/state', '/api/settings', '/api/export', '/api/import', '/api/reboot'):
    assert route in web
assert 'Never stream the raw config file' in web

storage = read('core/storage.cpp')
assert 'strcmp(schema, "smalltv-beszel/1") != 0' in storage
assert 'readBackup(doc)' in storage
assert 'Storage::backup(doc)' in web
assert 'EEPROM_BYTES = 4096' in storage

main = read('main.cpp')
assert 'WiFi.softAP(mainSetupApSsid());' in main
assert 'WiFi.softAP(mainSetupApSsid(), mainDevicePassword());' not in main
# 主循环不得关闭射频：WIFI_OFF 会中断 HTTP/mDNS 并被感知为"断网重连"
loop_body = main.split('void loop()', 1)[1]
assert 'WIFI_OFF' not in loop_body, 'loop() must not power down the radio'
assert 'WiFi.reconnect()' in loop_body, 'loop() should use a gentle reconnect'
# 复位原因必须上报，便于定位异常重启
assert 'doc["reset_reason"] = reset.reason;' in web
assert 'doc["reset_info"] = ESP.getResetReason();' in web
assert 'doc["exception_cause"] = reset.exccause;' in web
assert 'doc["exception_epc"] = reset.epc1;' in web
assert 'doc["last_reset_stage"] = ResetTrace::previousStage();' in web
assert 'ResetTrace::begin();' in main
trace = read('core/reset_trace.cpp')
assert 'rtcUserMemoryWrite' in trace and 'LittleFS' not in trace
assert 'constexpr uint32_t OFFSET = 124;' in trace
for origin in ('SettingsRestart', 'ImportRestart', 'ManualRestart', 'OtaRestart'):
    assert f'ResetTrace::mark(ResetTrace::Stage::{origin});' in web
# 跨重启审计：记录启动次数与上轮存活时长，偶发重启后可远程追溯
assert 'boot_count' in web and 'last_uptime_s' in web
restart_log = (FIRMWARE / 'core/restart_log.cpp').read_text(encoding='utf-8')
assert 'LittleFS' not in restart_log
assert 'rtcUserMemoryWrite' in restart_log and 'rtcUserMemoryRead' in restart_log
assert 'constexpr uint32_t FIRST_WORD = 32;' in restart_log
assert 'save(0);' in restart_log
assert 'RestartLog::tick' in main_source and 'RestartLog::begin' in main_source

# The settings must survive a settings POST and both backup formats.
for api, persisted in (('wolEnabled', 'wol_enabled'), ('pingHost', 'ping_host'), ('wolMacs', 'wol_macs')):
    assert f'doc["{api}"]' in settings_response
    assert f'doc["{persisted}"] = s.{api};' in storage
    assert f'doc["{persisted}"]' in web.split('static void handleImport()', 1)[1]
netwatch = read('core/netwatch.cpp')
assert netwatch.index('if (!enabled) return;') < netwatch.index('online = probe();')
assert 'policy =' not in netwatch.split('void Netwatch::tick(', 1)[1].split('const char* Netwatch::state', 1)[0]
assert 'uint8_t packet[102];' in netwatch and 'WOL_PORT = 9;' in netwatch
assert 'constexpr int WAKE_Y = SCREEN_H - 8;' in screen

print('security/redraw guards: passed')
