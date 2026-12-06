#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <ESP8266mDNS.h>
#include <time.h>

#include "config.h"
#include "runtime.h"
#include "storage.h"
#include "display.h"
#include "local_clock.h"
#include "web.h"
#include "beszel.h"
#include "screen.h"
#include "restart_log.h"
#include "reset_trace.h"
#include "netwatch.h"

static Settings g_settings;
static BeszelSnapshot g_snapshot;
static uint32_t g_wifiRecoveries = 0;
static bool g_apMode = false;
static bool g_settingsDirty = false;
static bool g_refreshRequested = true;
static uint32_t g_lastRefreshMs = 0;
static char g_devicePassword[24] = "";
static char g_setupSsid[32] = "";

bool mainApMode() { return g_apMode; }
bool mainWifiConnected() {
    return WiFi.status() == WL_CONNECTED && WiFi.localIP() != IPAddress(0U);
}
String mainIpAddress() {
    return g_apMode ? WiFi.softAPIP().toString() : WiFi.localIP().toString();
}
uint32_t mainUptimeSeconds() { return millis() / 1000UL; }
uint32_t mainWifiRecoveries() { return g_wifiRecoveries; }
uint32_t mainLastRefreshMs() { return g_lastRefreshMs; }
const char* mainDevicePassword() { return g_devicePassword; }
const char* mainWebPassword() {
    return g_settings.webPassword.isEmpty() ? mainDevicePassword() : g_settings.webPassword.c_str();
}
const char* mainSetupApSsid() { return g_setupSsid; }
int mainLastBridgeHttp() { return Beszel::lastHttpStatus(); }
const BeszelSnapshot* mainBeszelSnapshot() { return &g_snapshot; }
void mainTriggerRefresh() { g_refreshRequested = true; }
void mainSettingsChanged() {
    g_settingsDirty = true;
    g_refreshRequested = true;
    Netwatch::configure(g_settings);
    Beszel::applyDeviceOrder(g_snapshot, g_settings.deviceOrder);
    g_snapshot.fetchedAtMs = millis();
}

static void initDeviceIdentity() {
    uint8_t mac[6] = {0};
    WiFi.macAddress(mac);
    snprintf(g_devicePassword, sizeof(g_devicePassword),
             "stv-%02x%02x%02x%02x%02x%02x",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    snprintf(g_setupSsid, sizeof(g_setupSsid),
             "smalltv-beszel-%02x%02x", mac[4], mac[5]);
}

static void updateBrightness() {
    static uint8_t previous = 0;
    uint8_t brightness = g_settings.brightness;
    tm local{};
    if (g_settings.nightEnabled && LocalClock::read(time(nullptr), g_settings.tzMinutes, local)
        && LocalClock::inNightWindow(local.tm_hour * 60 + local.tm_min, g_settings.nightStart, g_settings.nightEnd)) {
        brightness = g_settings.nightBrightness;
    }
    if (brightness != previous) {
        Display::setBrightness(brightness);
        previous = brightness;
    }
}

static bool tryConnect() {
    if (g_settings.wifiSSID.isEmpty()) return false;

    constexpr int ATTEMPTS = 3;
    constexpr int ATTEMPT_TICKS = 120;
    for (int attempt = 1; attempt <= ATTEMPTS; ++attempt) {
        WiFi.persistent(false);
        WiFi.disconnect(true);
        WiFi.mode(WIFI_OFF);
        delay(150);
        WiFi.mode(WIFI_STA);
        WiFi.setSleepMode(WIFI_NONE_SLEEP);
        WiFi.setOutputPower(20.5);
        WiFi.setAutoReconnect(true);
        WiFi.hostname(MDNS_HOSTNAME);
        delay(100);

        Serial.printf("[wifi] attempt %d/%d: %s\n", attempt, ATTEMPTS, g_settings.wifiSSID.c_str());
        WiFi.begin(g_settings.wifiSSID.c_str(), g_settings.wifiPass.c_str());
        for (int i = 0; i < ATTEMPT_TICKS; ++i) {
            if (WiFi.status() == WL_CONNECTED) {
                Serial.printf("[wifi] connected ip=%s rssi=%d\n",
                              WiFi.localIP().toString().c_str(), WiFi.RSSI());
                return true;
            }
            Display::drawConnecting(g_settings.wifiSSID.c_str(), i + (attempt - 1) * ATTEMPT_TICKS);
            delay(500);
        }
        delay(1500);
    }
    return false;
}

static void startApMode() {
    g_apMode = true;
    WiFi.mode(WIFI_AP);
    WiFi.softAP(mainSetupApSsid());
    Display::drawSetupMode(mainSetupApSsid(), WiFi.softAPIP().toString().c_str());
}

static bool fetchBeszel() {
    ResetTrace::mark(ResetTrace::Stage::Fetch);
    g_refreshRequested = false;
    g_lastRefreshMs = millis();

    BeszelSnapshot next;
    const bool ok = Beszel::fetch(g_settings.bridgeUrl, next);
    if (ok) {
        Beszel::applyDeviceOrder(next, g_settings.deviceOrder);
        // 内容没变就不更新 fetchedAtMs，避免无意义的重绘和白框重置。
        // Beszel 实际每 15–45 秒才刷新一次，短间隔轮询大多拿到重复数据。
        const bool same = g_snapshot.valid && Beszel::sameContent(g_snapshot, next);
        if (same) {
            g_snapshot.fresh = next.fresh;
            g_snapshot.bridgeTs = next.bridgeTs;
        } else {
            g_snapshot = next;
        }
        Serial.printf("[beszel] ok hosts=%u http=%d %s\n", g_snapshot.deviceCount,
                      mainLastBridgeHttp(), same ? "unchanged" : "updated");
    } else if (g_snapshot.valid) {
        g_snapshot.fresh = false;
        strncpy(g_snapshot.error, next.error, sizeof(g_snapshot.error) - 1);
        g_snapshot.error[sizeof(g_snapshot.error) - 1] = 0;
        Serial.printf("[beszel] stale http=%d err=%s\n", mainLastBridgeHttp(), g_snapshot.error);
    } else {
        next.fetchedAtMs = millis();
        g_snapshot = next;
        Serial.printf("[beszel] failed http=%d err=%s\n", mainLastBridgeHttp(), g_snapshot.error);
    }
    return ok;
}

static void drawSingleScreen() {
    Display::resetSystemScreens();
    Screen::draw(g_settings, g_snapshot, millis(), mainWifiConnected());
}

void setup() {
    ResetTrace::begin();
    RestartLog::begin();
    Serial.begin(115200);
    Serial.println(F("\n=== SmallTV Beszel v" FW_VERSION " ==="));

    initDeviceIdentity();

    Display::begin();
    Display::drawSplash("booting");
    delay(300);

    ResetTrace::mark(ResetTrace::Stage::Storage);
    Storage::begin();
    g_settings = Storage::load();
    updateBrightness();
    Display::setInvert(g_settings.invertDisplay);

    ResetTrace::mark(ResetTrace::Stage::Wifi);
    Display::drawSplash("connecting wifi");
    if (!tryConnect()) {
        startApMode();
    } else {
        ResetTrace::mark(ResetTrace::Stage::Time);
        MDNS.begin(MDNS_HOSTNAME);
        Display::drawSplash("syncing time");
        configTime(0, 0, "ntp.aliyun.com", "ntp.tencent.com", "pool.ntp.org");
        for (int i = 0; i < 20 && time(nullptr) <= LocalClock::MIN_EPOCH; ++i) delay(250);
        updateBrightness();
    }

    ResetTrace::mark(ResetTrace::Stage::Web);
    Netwatch::configure(g_settings);
    Web::begin(g_settings);

    if (!g_apMode) {
        Display::drawSplash("fetching beszel");
        fetchBeszel();
        ResetTrace::mark(ResetTrace::Stage::Draw);
        updateBrightness();
        drawSingleScreen();
    }
    ResetTrace::mark(ResetTrace::Stage::Running);
}

void loop() {
    Web::loop();
    if (!g_apMode) MDNS.update();

    const uint32_t now = millis();

    // Wi-Fi 看门狗：弱网抖动时只做温和重连，绝不关闭射频。
    // 关闭射频会中断已建立的 HTTP/mDNS 连接，并被用户感知为"断网重连"。
    // 只有连续多次失败后才升级为重连，射频参数只在 setup 里设置一次。
    static uint32_t lastWifiCheck = 0;
    static uint32_t wifiDownSince = 0;
    static uint8_t wifiFailCount = 0;
    if (!g_apMode && now - lastWifiCheck >= 10000) {
        lastWifiCheck = now;
        if (mainWifiConnected()) {
            wifiDownSince = 0;
            wifiFailCount = 0;
        } else {
            if (wifiDownSince == 0) wifiDownSince = now;
            // 只有连续掉线 5 分钟才介入：频繁重连会触发 DHCP 重新租约，
            // 反而让网页和取数持续卡顿。SDK 的 autoReconnect 会先自行尝试。
            if (now - wifiDownSince >= 300000) {
                ++wifiFailCount;
                // 先温和重连；连续多次仍失败才做一次完整重连
                if (wifiFailCount < 3) {
                    WiFi.reconnect();
                } else {
                    wifiFailCount = 0;
                    WiFi.disconnect(false);
                    WiFi.begin(g_settings.wifiSSID.c_str(), g_settings.wifiPass.c_str());
                }
                wifiDownSince = now;
                ++g_wifiRecoveries;
            }
        }
    }

    // 定期重新固定射频参数：休眠/省电策略会让网页与取数出现数秒级延迟。
    static uint32_t lastRadioFix = 0;
    if (!g_apMode && mainWifiConnected() && now - lastRadioFix >= 30000) {
        lastRadioFix = now;
        WiFi.setSleepMode(WIFI_NONE_SLEEP);
    }

    // 取数失败时退避，避免频繁阻塞主循环拖垮 Wi-Fi 与网页响应。
    static uint8_t fetchFails = 0;
    const uint32_t fetchInterval = (uint32_t)g_settings.refreshSec * 1000UL
        * (fetchFails >= 3 ? 4 : (fetchFails >= 1 ? 2 : 1));
    if (!g_apMode && mainWifiConnected()
        && (g_refreshRequested || now - g_lastRefreshMs >= fetchInterval)) {
        ESP.wdtFeed();
        const bool ok = fetchBeszel();
        ResetTrace::mark(ResetTrace::Stage::Running);
        ESP.wdtFeed();
        fetchFails = ok ? 0 : (fetchFails >= 6 ? 6 : fetchFails + 1);
    }

    static uint32_t lastNtpRetry = 0;
    if (!g_apMode && time(nullptr) <= LocalClock::MIN_EPOCH && now - lastNtpRetry >= 10000) {
        lastNtpRetry = now;
        configTime(0, 0, "ntp.aliyun.com", "ntp.tencent.com", "pool.ntp.org");
    }

    if (g_settingsDirty) {
        g_settingsDirty = false;
        Display::setInvert(g_settings.invertDisplay);
    }

    if (!g_apMode) Netwatch::tick(mainWifiConnected());
    static uint32_t lastTick = 0;
    const uint32_t tickTime = millis();
    if (tickTime - lastTick >= 50) {
        lastTick = tickTime;
        updateBrightness();
        if (!g_apMode) Screen::tick(g_settings, g_snapshot, tickTime, mainWifiConnected());
    }

    RestartLog::tick(millis());

    delay(10);
}
