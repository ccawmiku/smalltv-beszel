#include "web.h"
#include <LittleFS.h>
#include "config.h"
#include "local_clock.h"
#include "runtime.h"
#include "display.h"
#include <ESP8266HTTPUpdateServer.h>
#include <ESP8266WebServer.h>
#include <ESP8266WiFi.h>
#include <time.h>
#include <sys/time.h>

static ESP8266WebServer server(80);
static ESP8266HTTPUpdateServer updater;
static Settings* pSettings = nullptr;
static constexpr const char* WEB_USER = "admin";

static bool requireAuth() {
    if (server.authenticate(WEB_USER, mainWebPassword())) return true;
    server.requestAuthentication(BASIC_AUTH, "SmallTV Beszel");
    return false;
}

static void sendJson(JsonDocument& doc) {
    String out;
    serializeJson(doc, out);
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "application/json; charset=utf-8", out);
}

static void sendError(int code, const char* message) {
    JsonDocument doc;
    doc["error"] = message;
    String out;
    serializeJson(doc, out);
    server.send(code, "application/json; charset=utf-8", out);
}

static void settingsDoc(JsonDocument& doc, const Settings& s, bool masked) {
    doc["wifiSSID"] = s.wifiSSID;
    doc["wifiPass"] = masked && !s.wifiPass.isEmpty() ? String("***") : s.wifiPass;
    doc["bridgeUrl"] = s.bridgeUrl;
    doc["refreshSec"] = s.refreshSec;
    doc["brightness"] = s.brightness;
    doc["tzMinutes"] = s.tzMinutes;
    doc["nightEnabled"] = s.nightEnabled;
    doc["nightStart"] = s.nightStart;
    doc["nightEnd"] = s.nightEnd;
    doc["nightBrightness"] = s.nightBrightness;
    doc["invertDisplay"] = s.invertDisplay;
    doc["showTemperature"] = s.showTemperature;
}

static void handleState() {
    if (!requireAuth()) return;
    JsonDocument doc;
    const BeszelSnapshot* snapshot = mainBeszelSnapshot();
    doc["fw"] = FW_VERSION;
    doc["mode"] = mainApMode() ? "ap" : "station";
    doc["wifi"] = mainWifiConnected() ? "connected" : (mainApMode() ? "ap" : "disconnected");
    doc["ip"] = mainIpAddress();
    doc["ssid"] = mainApMode() ? String(mainSetupApSsid()) : WiFi.SSID();
    doc["rssi"] = WiFi.RSSI();
    doc["uptime_s"] = mainUptimeSeconds();
    doc["heap"] = ESP.getFreeHeap();
    doc["maxblk"] = ESP.getMaxFreeBlockSize();
    doc["bridge_http"] = mainLastBridgeHttp();
    doc["bridge_valid"] = snapshot->valid;
    doc["bridge_fresh"] = snapshot->fresh;
    doc["bridge_error"] = snapshot->error;
    doc["bridge_age_s"] = snapshot->valid ? (millis() - snapshot->fetchedAtMs) / 1000UL : 0;

    timeval utc{};
    gettimeofday(&utc, nullptr);
    doc["time_synced"] = utc.tv_sec > LocalClock::MIN_EPOCH;
    doc["epoch"] = static_cast<uint32_t>(utc.tv_sec);
    doc["epoch_ms"] = static_cast<uint64_t>(utc.tv_sec) * 1000 + utc.tv_usec / 1000;
    doc["uptime_ms"] = millis();
    JsonObject devices = doc["devices"].to<JsonObject>();
    devices["total"] = snapshot->totalDevices;
    devices["online"] = snapshot->onlineDevices;
    devices["warn"] = snapshot->warnDevices;
    devices["offline"] = snapshot->offlineDevices;
    JsonArray deviceItems = devices["items"].to<JsonArray>();
    for (uint8_t i = 0; i < snapshot->deviceCount; ++i) {
        JsonObject item = deviceItems.add<JsonObject>();
        item["s"] = snapshot->devices[i].status;
        item["l"] = snapshot->devices[i].load;
        item["r"] = snapshot->devices[i].ram;
        item["c"] = snapshot->devices[i].cpu;
        item["b"] = snapshot->devices[i].netBPS;
    }

    JsonObject network = doc["network"].to<JsonObject>();
    const auto addProbes = [](JsonArray items, const BeszelNetworkPoint* probes, uint8_t count) {
        for (uint8_t i = 0; i < count; ++i) {
            JsonObject item = items.add<JsonObject>();
            item["loss"] = probes[i].loss;
            item["latency"] = probes[i].latency;
            item["ok"] = probes[i].available;
            item["v"] = probes[i].level;
        }
    };
    addProbes(network["icmp"].to<JsonArray>(), snapshot->icmp, snapshot->icmpCount);
    addProbes(network["tcp"].to<JsonArray>(), snapshot->tcp, snapshot->tcpCount);
    sendJson(doc);
}

static void handleGetSettings() {
    if (!requireAuth()) return;
    JsonDocument doc;
    settingsDoc(doc, *pSettings, true);
    sendJson(doc);
}

static void applyString(JsonDocument& doc, const char* key, String& target, bool preserveMask) {
    JsonVariant value = doc[key];
    if (!value.is<const char*>()) return;
    const char* text = value.as<const char*>();
    if (preserveMask && strcmp(text, "***") == 0) return;
    target = text;
}

static void handlePostSettings() {
    if (!requireAuth()) return;
    JsonDocument doc;
    const DeserializationError err = deserializeJson(doc, server.arg("plain"));
    if (err || !doc.is<JsonObject>()) {
        sendError(400, "设置格式错误");
        return;
    }

    Settings updated = *pSettings;
    applyString(doc, "wifiSSID", updated.wifiSSID, false);
    applyString(doc, "wifiPass", updated.wifiPass, true);
    applyString(doc, "bridgeUrl", updated.bridgeUrl, false);
    const JsonVariant webPassword = doc["webPassword"];
    if (!webPassword.isNull()) {
        if (!webPassword.is<const char*>()) {
            sendError(400, "管理密码格式错误");
            return;
        }
        const String candidate = webPassword.as<const char*>();
        if (!candidate.isEmpty()) {
            if (!Storage::validWebPassword(candidate)) {
                sendError(400, "管理密码须为 1–64 个可打印 ASCII 字符");
                return;
            }
            updated.webPassword = candidate;
        }
    }
    if (doc["refreshSec"].is<int>()) updated.refreshSec = doc["refreshSec"].as<int>();
    if (doc["brightness"].is<int>()) updated.brightness = doc["brightness"].as<int>();
    if (doc["tzMinutes"].is<int>()) updated.tzMinutes = doc["tzMinutes"].as<int>();
    if (doc["nightEnabled"].is<bool>()) updated.nightEnabled = doc["nightEnabled"].as<bool>();
    if (doc["nightStart"].is<uint16_t>() && doc["nightStart"].as<uint16_t>() < 1440) {
        updated.nightStart = doc["nightStart"].as<uint16_t>();
    }
    if (doc["nightEnd"].is<uint16_t>() && doc["nightEnd"].as<uint16_t>() < 1440) {
        updated.nightEnd = doc["nightEnd"].as<uint16_t>();
    }
    if (doc["nightBrightness"].is<int>()) {
        updated.nightBrightness = constrain(doc["nightBrightness"].as<int>(), 5, 100);
    }
    if (doc["invertDisplay"].is<bool>()) updated.invertDisplay = doc["invertDisplay"].as<bool>();
    if (doc["showTemperature"].is<bool>()) updated.showTemperature = doc["showTemperature"].as<bool>();
    Storage::normalize(updated);
    if (updated.nightEnabled && updated.nightStart == updated.nightEnd) {
        sendError(400, "夜间模式的开始时间和结束时间需要不同");
        return;
    }

    if (!Storage::save(updated)) {
        sendError(500, "设置保存失败");
        return;
    }

    const bool networkChanged = updated.wifiSSID != pSettings->wifiSSID
                             || updated.wifiPass != pSettings->wifiPass;
    const bool webPasswordChanged = updated.webPassword != pSettings->webPassword;
    *pSettings = updated;
    mainSettingsChanged();

    const bool restart = webPasswordChanged || (doc["_restart"] | networkChanged);
    JsonDocument reply;
    reply["ok"] = true;
    reply["restart"] = restart;
    sendJson(reply);
    if (restart) {
        delay(300);
        ESP.restart();
    }
}

static void handleExport() {
    if (!requireAuth()) return;

    // Never stream the raw config file: it may contain stale fields from an old
    // project. Export only the current normalized schema and current values.
    JsonDocument doc;
    Storage::encode(doc, *pSettings);

    String out;
    serializeJson(doc, out);
    server.sendHeader("Content-Disposition", "attachment; filename=smalltv-beszel-config.json");
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "application/json; charset=utf-8", out);
}

static void handleImport() {
    if (!requireAuth()) return;
    JsonDocument doc;
    if (deserializeJson(doc, server.arg("plain")) || !doc.is<JsonObject>()
        || !doc["schema"].is<const char*>()
        || strcmp(doc["schema"].as<const char*>(), "smalltv-beszel/1") != 0
        || !doc["wifi_ssid"].is<const char*>()
        || (!doc["web_password"].isNull()
            && (!doc["web_password"].is<const char*>() || !Storage::validWebPassword(doc["web_password"].as<const char*>())))) {
        sendError(400, "请使用本设备导出的设置备份");
        return;
    }

    File file = LittleFS.open("/config.tmp", "w");
    if (!file) {
        sendError(500, "无法写入设置");
        return;
    }
    const size_t written = serializeJson(doc, file);
    file.close();
    if (!written || !LittleFS.rename("/config.tmp", "/config.json")) {
        sendError(500, "恢复设置失败");
        return;
    }

    JsonDocument reply;
    reply["ok"] = true;
    reply["restart"] = true;
    sendJson(reply);
    delay(300);
    ESP.restart();
}

static void handleReboot() {
    if (!requireAuth()) return;
    JsonDocument reply;
    reply["ok"] = true;
    reply["restart"] = true;
    sendJson(reply);
    delay(300);
    ESP.restart();
}

static const char RECOVERY_PAGE[] PROGMEM = R"HTML(
<!doctype html><html lang="zh-CN"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>SmallTV Beszel</title>
<body style="font-family:system-ui;max-width:680px;margin:40px auto;padding:0 18px;line-height:1.6">
<h1>SmallTV Beszel</h1>
<p>设备网页文件系统尚未上传，当前显示的是恢复页面。请先上传固件，再上传同一次构建的文件系统。</p>
<p><a href="/api/export">导出设置备份</a></p>
<form method="post" action="/update" enctype="multipart/form-data">
  <label>固件文件 <input type="file" name="firmware" accept=".bin" required></label>
  <button>上传固件</button>
</form>
<form method="post" action="/update" enctype="multipart/form-data">
  <label>文件系统 <input type="file" name="filesystem" accept=".bin" required></label>
  <button>上传文件系统</button>
</form>
</body></html>
)HTML";

static bool serveStatic(const String& uri) {
    if (uri.indexOf("..") >= 0) return false;
    const String path = "/web" + (uri == "/" ? String("/index.html") : uri);
    const String actual = LittleFS.exists(path + ".gz") ? path + ".gz" : path;
    if (!LittleFS.exists(actual)) return false;
    File file = LittleFS.open(actual, "r");
    if (!file) return false;
    const char* type = path.endsWith(".js") ? "application/javascript"
                     : path.endsWith(".css") ? "text/css"
                     : path.endsWith(".ttf") ? "font/ttf"
                     : "text/html; charset=utf-8";
    server.sendHeader("Cache-Control", "no-cache");
    server.streamFile(file, type);
    file.close();
    return true;
}

void Web::begin(Settings& settings) {
    pSettings = &settings;

    server.on("/update", HTTP_GET, []() {
        if (!requireAuth()) return;
        server.send_P(200, "text/html; charset=utf-8", RECOVERY_PAGE);
    });
    updater.setup(&server, "/update", WEB_USER, mainWebPassword());
    // ESP8266HTTPUpdateServer writes via Update.write(); its progress callback is
    // not guaranteed to fire. Keep OTA UI independent from upload timing.

    server.on("/api/state", HTTP_GET, handleState);
    server.on("/api/settings", HTTP_GET, handleGetSettings);
    server.on("/api/settings", HTTP_POST, handlePostSettings);
    server.on("/api/export", HTTP_GET, handleExport);
    server.on("/api/import", HTTP_POST, handleImport);
    server.on("/api/reboot", HTTP_POST, handleReboot);
    server.on("/api/refresh", HTTP_POST, []() {
        if (!requireAuth()) return;
        mainTriggerRefresh();
        JsonDocument reply;
        reply["ok"] = true;
        sendJson(reply);
    });

    server.onNotFound([]() {
        if (!requireAuth()) return;
        if (serveStatic(server.uri())) return;
        if (server.uri() == "/") server.send_P(200, "text/html; charset=utf-8", RECOVERY_PAGE);
        else sendError(404, "页面不存在");
    });
    server.begin();
}

void Web::loop() {
    server.handleClient();
}
