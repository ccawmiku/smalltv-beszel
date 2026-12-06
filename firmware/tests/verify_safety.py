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
# RAM 读数需要总量，缺失时退回百分比
assert 'ramTotalMb' in beszel
# 字体缓存必须在 HTTP/JSON 分配前无条件释放：这是防复位的必要步骤，不是性能浪费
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
assert 'reset_reason' in web
# 跨重启审计：记录启动次数与上轮存活时长，偶发重启后可远程追溯
assert 'boot_count' in web and 'last_uptime_s' in web
restart_log = (FIRMWARE / 'core/restart_log.cpp').read_text(encoding='utf-8')
# 审计只能写 RTC 内存：写 LittleFS 会磨损文件系统并导致运行数小时后崩溃
assert 'LittleFS' not in restart_log
assert 'rtcUserMemoryWrite' in restart_log
assert 'RestartLog::tick' in main_source and 'RestartLog::begin' in main_source

# 路由器离线自动唤醒：时序常量与提示文案必须存在
netwatch = (FIRMWARE / 'core/netwatch.cpp').read_text(encoding='utf-8')
for token in ('OFFLINE_DETECT_MS = 30000', 'COUNTDOWN_MS = 30000',
              'WAIT_MS = 300000', 'RESEND_MS = 15000', 'MAX_CYCLES = 2',
              'RT FAILED', 'WAITING %lus'):
    assert token in netwatch, token
assert 'Netwatch::tick(now, mainWifiConnected());' in main_source
assert 'Netwatch::configure(g_settings);' in main_source
assert 'wolEnabled' in web and 'wolMacs' in web
# 默认同时预填当前 MAC 与硬件永久 MAC，规避 MAC 被改导致的唤醒失败
config = (FIRMWARE / 'core/config.h').read_text(encoding='utf-8')
assert '50:D2:F5:AA:BB:C0' in config and '4C:36:4E:45:F8:17' in config
assert 'paintWakeLabel();' in screen

print('security/redraw guards: passed')
