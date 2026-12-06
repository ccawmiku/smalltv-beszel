#include "web.h"
#include <LittleFS.h>
#include "config.h"
#include "local_clock.h"
#include "runtime.h"
#include "display.h"
#include "restart_log.h"
#include "reset_trace.h"
#include "netwatch.h"
#include <ESP8266HTTPUpdateServer.h>
#include <ESP8266WebServer.h>
#include <ESP8266WiFi.h>
#include <Updater.h>
#include <time.h>
#include <sys/time.h>

static ESP8266WebServer server(80);
static ESP8266HTTPUpdateServer updater;
static Settings* pSettings = nullptr;
static constexpr const char* WEB_USER = "admin";

static bool requireAuth() {
    return true;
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
    JsonArray deviceOrder = doc["deviceOrder"].to<JsonArray>();
    int start = 0;
    while (start < static_cast<int>(s.deviceOrder.length())) {
        const int comma = s.deviceOrder.indexOf(',', start);
        const int end = comma < 0 ? s.deviceOrder.length() : comma;
        deviceOrder.add(s.deviceOrder.substring(start, end));
        if (comma < 0) break;
        start = comma + 1;
    }
    JsonArray preferences = doc["devicePreferences"].to<JsonArray>();
    for (uint8_t i = 0; i < s.devicePreferenceCount; ++i) {
        JsonObject item = preferences.add<JsonObject>();
        item["id"] = s.devicePreferences[i].id;
        item["label"] = s.devicePreferences[i].label;
        item["color"] = s.devicePreferences[i].color;
    }
    doc["refreshSec"] = s.refreshSec;
    doc["brightness"] = s.brightness;
    doc["tzMinutes"] = s.tzMinutes;
    doc["nightEnabled"] = s.nightEnabled;
    doc["nightStart"] = s.nightStart;
    doc["nightEnd"] = s.nightEnd;
    doc["nightBrightness"] = s.nightBrightness;
    doc["invertDisplay"] = s.invertDisplay;
    doc["showTemperature"] = s.showTemperature;
    doc["rotateSec"] = s.rotateSec;
    doc["wolEnabled"] = s.wolEnabled;
    doc["pingHost"] = s.pingHost;
    doc["wolMacs"] = s.wolMacs;
    JsonArray statusColors = doc["statusColors"].to<JsonArray>();
    for (uint8_t color : s.statusColors) statusColors.add(color);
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
    doc["wifi_recoveries"] = mainWifiRecoveries();
    doc["heap"] = ESP.getFreeHeap();
    doc["maxblk"] = ESP.getMaxFreeBlockSize();
    doc["min_free_stack"] = ESP.getFreeContStack();
    const auto& reset = *ESP.getResetInfoPtr();
    doc["reset_reason"] = reset.reason;
    doc["reset_info"] = ESP.getResetReason();
    doc["exception_cause"] = reset.exccause;
    doc["exception_epc"] = reset.epc1;
    doc["last_reset_stage"] = ResetTrace::previousStage();
    doc["last_reset_stage_ms"] = ResetTrace::previousMillis();
    // 跨重启审计：启动次数、上轮存活时长、历史最短存活，用于定位周期性重启。
    const RestartLog::Entry& boot = RestartLog::current();
    doc["boot_count"] = boot.bootCount;
    doc["last_uptime_s"] = boot.lastUptimeSec;
    doc["min_uptime_s"] = boot.minUptimeSec;
    doc["restart_log_ok"] = boot.ok;
    doc["wol_enabled"] = pSettings->wolEnabled;
    doc["wol_state"] = Netwatch::state();
    doc["wol_sent"] = Netwatch::sentPackets();
    char wakeLabel[16];
    uint16_t wakeColor;
    Netwatch::label(wakeLabel, wakeColor);
    doc["wol_label"] = wakeLabel;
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
        item["id"] = snapshot->devices[i].id;
        item["name"] = snapshot->devices[i].name;
        item["s"] = snapshot->devices[i].status;
        item["l"] = snapshot->devices[i].load;
        item["r"] = snapshot->devices[i].ram;
        item["c"] = snapshot->devices[i].cpu;
        item["lp"] = snapshot->devices[i].loadPct;
        item["rp"] = snapshot->devices[i].ramPct;
        item["rm"] = snapshot->devices[i].ramTotalMb;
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

static bool applyDeviceOrder(JsonVariant value, String& target) {
    if (!value.is<JsonArray>()) return false;
    JsonArrayConst items = value.as<JsonArrayConst>();
    if (items.size() > 10) return false;
    String packed;
    for (JsonVariantConst item : items) {
        if (!item.is<const char*>()) return false;
        const char* id = item.as<const char*>();
        const size_t length = strlen(id);
        if (!length || length >= 16 || strchr(id, ',')) return false;
        String wrapped = "," + packed + ",";
        if (wrapped.indexOf(String(",") + id + ",") >= 0) return false;
        if (!packed.isEmpty()) packed += ',';
        packed += id;
    }
    target = packed;
    return true;
}

static bool applyDevicePreferences(JsonVariant value, Settings& target) {
    if (!value.is<JsonArray>()) return false;
    JsonArrayConst items = value.as<JsonArrayConst>();
    if (items.size() > 10) return false;
    DevicePreference next[10];
    uint8_t count = 0;
    for (JsonVariantConst item : items) {
        if (!item.is<JsonObjectConst>()) return false;
        const char* id = item["id"] | "";
        const char* label = item["label"] | "";
        const int color = item["color"] | 0;
        const size_t idLength = strlen(id), labelLength = strlen(label);
        if (!idLength || idLength >= sizeof(next[0].id) || labelLength > 2 || color < 0 || color > 4) return false;
        for (size_t i = 0; i < labelLength; ++i) {
            const char ch = label[i];
            if (!((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z')
                || (ch >= '0' && ch <= '9'))) return false;
        }
        for (uint8_t i = 0; i < count; ++i) if (strcmp(next[i].id, id) == 0) return false;
        strlcpy(next[count].id, id, sizeof(next[count].id));
        strlcpy(next[count].label, label, sizeof(next[count].label));
        next[count].color = static_cast<uint8_t>(color);
        ++count;
    }
    memcpy(target.devicePreferences, next, sizeof(next));
    target.devicePreferenceCount = count;
    return true;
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
    if (!doc["deviceOrder"].isNull() && !applyDeviceOrder(doc["deviceOrder"], updated.deviceOrder)) {
        sendError(400, "设备排序格式错误");
        return;
    }
    if (!doc["devicePreferences"].isNull()
        && !applyDevicePreferences(doc["devicePreferences"], updated)) {
        sendError(400, "设备标签或颜色格式错误");
        return;
    }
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
    if (!Storage::applyRotateSec(doc["rotateSec"], updated)) {
        sendError(400, "高亮轮换间隔必须为 1、3、5 或 10 秒");
        return;
    }
    if (!Storage::applyStatusColors(doc["statusColors"], updated)) {
        sendError(400, "状态颜色必须包含 5 个 0–9 的整数");
        return;
    }
    if (!Storage::applyWakeSettings(doc["wolEnabled"], doc["pingHost"], doc["wolMacs"], updated)) {
        sendError(400, "探测地址须为 IPv4 地址，唤醒 MAC 须为 1–8 个不同的单播 MAC，以逗号分隔");
        return;
    }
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
        ResetTrace::mark(ResetTrace::Stage::SettingsRestart);
        RestartLog::save(millis());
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

    Settings imported;
    if (!Storage::applyRotateSec(doc["rotate_sec"], imported)
        || !Storage::applyStatusColors(doc["status_colors"], imported)
        || !Storage::applyWakeSettings(doc["wol_enabled"], doc["ping_host"], doc["wol_macs"], imported)) {
        sendError(400, "备份中的轮换间隔、状态颜色或自动唤醒设置无效");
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
    Storage::backup(doc);

    JsonDocument reply;
    reply["ok"] = true;
    reply["restart"] = true;
    sendJson(reply);
    delay(300);
    ResetTrace::mark(ResetTrace::Stage::ImportRestart);
    RestartLog::save(millis());
    ESP.restart();
}

static void handleReboot() {
    if (!requireAuth()) return;
    JsonDocument reply;
    reply["ok"] = true;
    reply["restart"] = true;
    sendJson(reply);
    delay(300);
    ResetTrace::mark(ResetTrace::Stage::ManualRestart);
    RestartLog::save(millis());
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
                     : path.endsWith(".png") ? "image/png"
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
    updater.setup(&server, "/update");
    Update.onEnd([] {
        if (!Update.hasError()) {
            ResetTrace::mark(ResetTrace::Stage::OtaRestart);
            RestartLog::save(millis());
        }
    });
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
