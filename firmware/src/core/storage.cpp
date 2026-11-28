#include "storage.h"
#include "config.h"
#include <LittleFS.h>
static constexpr const char* CFG_PATH = "/config.json";

void Storage::begin() {
    LittleFS.begin();
}

void Storage::normalize(Settings& s) {
    if (s.refreshSec < 10) s.refreshSec = 10;
    if (s.refreshSec > 600) s.refreshSec = 600;
    if (s.brightness < 5) s.brightness = 5;
    if (s.brightness > 100) s.brightness = 100;
    if (s.tzMinutes < -720) s.tzMinutes = -720;
    if (s.tzMinutes > 840) s.tzMinutes = 840;
    if (s.bridgeUrl.length() > 160) s.bridgeUrl.remove(160);
}

Settings Storage::load() {
    Settings s;
    File f = LittleFS.open(CFG_PATH, "r");
    if (!f) return s;

    JsonDocument doc;
    auto err = deserializeJson(doc, f);
    f.close();
    if (err || !doc.is<JsonObject>()) return s;

    const char* schema = doc["schema"] | "";
    if (schema[0] != 0 && strcmp(schema, "smalltv-beszel/1") != 0) {
        // A foreign schema is never partially imported.
        return s;
    }
    if (schema[0] == 0) {
        // One-time migration path: keep only Wi-Fi credentials so the
        // firmware-first flash can still reach the web UI for the LittleFS
        // update. Do not import any old glow/account/page settings.
        s.wifiSSID = doc["wifi_ssid"] | "";
        s.wifiPass = doc["wifi_pass"] | "";
        return s;
    }

    s.wifiSSID = doc["wifi_ssid"] | "";
    s.wifiPass = doc["wifi_pass"] | "";
    s.bridgeUrl = doc["bridge_url"] | "http://192.168.1.1:8092/v1/snapshot";
    s.refreshSec = doc["refresh_sec"] | DEFAULT_REFRESH_SEC;
    s.brightness = doc["brightness"] | DEFAULT_BRIGHTNESS;
    s.tzMinutes = doc["tz_minutes"] | DEFAULT_TZ_MINUTES;
    s.invertDisplay = doc["invert_display"] | true;
    s.showTemperature = doc["show_temperature"] | true;
    Storage::normalize(s);
    return s;
}

bool Storage::save(const Settings& s) {
    JsonDocument doc;
    doc["schema"] = "smalltv-beszel/1";
    doc["wifi_ssid"] = s.wifiSSID;
    doc["wifi_pass"] = s.wifiPass;
    doc["bridge_url"] = s.bridgeUrl;
    doc["refresh_sec"] = s.refreshSec;
    doc["brightness"] = s.brightness;
    doc["tz_minutes"] = s.tzMinutes;
    doc["invert_display"] = s.invertDisplay;
    doc["show_temperature"] = s.showTemperature;

    File f = LittleFS.open("/config.tmp", "w");
    if (!f) return false;
    const size_t n = serializeJson(doc, f);
    f.close();
    if (!n) {
        LittleFS.remove("/config.tmp");
        return false;
    }
    return LittleFS.rename("/config.tmp", CFG_PATH);
}

void Storage::factoryReset() {
    LittleFS.remove(CFG_PATH);
}
