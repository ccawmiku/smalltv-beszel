#include "storage.h"
#include "config.h"
#include <LittleFS.h>
static constexpr const char* CFG_PATH = "/config.json";

void Storage::begin() {
    LittleFS.begin();
}

bool Storage::validWebPassword(const String& password) {
    if (password.isEmpty() || password.length() > 64) return false;
    for (size_t i = 0; i < password.length(); ++i) {
        if (password[i] < ' ' || password[i] > '~') return false;
    }
    return true;
}

void Storage::normalize(Settings& s) {
    if (s.refreshSec < 10) s.refreshSec = 10;
    if (s.refreshSec > 600) s.refreshSec = 600;
    if (s.brightness < 5) s.brightness = 5;
    if (s.brightness > 100) s.brightness = 100;
    if (s.nightBrightness < 5) s.nightBrightness = 5;
    if (s.nightBrightness > 100) s.nightBrightness = 100;
    if (s.nightStart >= 1440) s.nightStart = Settings{}.nightStart;
    if (s.nightEnd >= 1440) s.nightEnd = Settings{}.nightEnd;
    if (s.tzMinutes < -720) s.tzMinutes = -720;
    if (s.tzMinutes > 840) s.tzMinutes = 840;
    if (s.bridgeUrl.length() > 160) s.bridgeUrl.remove(160);
    if (s.deviceOrder.length() > 160) s.deviceOrder = "";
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
    if (strcmp(schema, "smalltv-beszel/1") != 0) {
        // Old glimmer configurations are never imported. After the firmware-
        // first OTA the device starts its WPA2 setup AP, allowing the matching
        // LittleFS image and new settings to be uploaded without trusting any
        // stale fields from another project.
        return s;
    }

    s.wifiSSID = doc["wifi_ssid"] | "";
    s.wifiPass = doc["wifi_pass"] | "";
    s.webPassword = doc["web_password"] | "";
    if (!validWebPassword(s.webPassword)) s.webPassword.clear();
    s.bridgeUrl = doc["bridge_url"] | "http://192.168.1.1:8092/v1/snapshot";
    s.deviceOrder = doc["device_order"] | "";
    JsonArray preferences = doc["device_preferences"].as<JsonArray>();
    for (JsonObject item : preferences) {
        if (s.devicePreferenceCount >= 10) break;
        const char* id = item["id"] | "";
        const char* label = item["label"] | "";
        const int color = item["color"] | 0;
        if (!id[0] || strlen(id) >= sizeof(s.devicePreferences[0].id)
            || strlen(label) > 2 || color < 0 || color > 4) continue;
        bool validLabel = true;
        for (const char* p = label; *p; ++p) {
            if (!((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z')
                || (*p >= '0' && *p <= '9'))) validLabel = false;
        }
        if (!validLabel) continue;
        DevicePreference& pref = s.devicePreferences[s.devicePreferenceCount++];
        strlcpy(pref.id, id, sizeof(pref.id));
        strlcpy(pref.label, label, sizeof(pref.label));
        pref.color = static_cast<uint8_t>(color);
    }
    s.refreshSec = doc["refresh_sec"] | DEFAULT_REFRESH_SEC;
    s.brightness = doc["brightness"] | DEFAULT_BRIGHTNESS;
    s.tzMinutes = doc["tz_minutes"] | DEFAULT_TZ_MINUTES;
    s.nightEnabled = doc["night_enabled"] | s.nightEnabled;
    s.nightStart = doc["night_start"] | s.nightStart;
    s.nightEnd = doc["night_end"] | s.nightEnd;
    s.nightBrightness = doc["night_brightness"] | s.nightBrightness;
    s.invertDisplay = doc["invert_display"] | true;
    s.showTemperature = doc["show_temperature"] | true;
    Storage::normalize(s);
    return s;
}

void Storage::encode(JsonDocument& doc, const Settings& s) {
    doc["schema"] = "smalltv-beszel/1";
    doc["wifi_ssid"] = s.wifiSSID;
    doc["wifi_pass"] = s.wifiPass;
    if (!s.webPassword.isEmpty()) doc["web_password"] = s.webPassword;
    doc["bridge_url"] = s.bridgeUrl;
    doc["device_order"] = s.deviceOrder;
    JsonArray preferences = doc["device_preferences"].to<JsonArray>();
    for (uint8_t i = 0; i < s.devicePreferenceCount; ++i) {
        JsonObject item = preferences.add<JsonObject>();
        item["id"] = s.devicePreferences[i].id;
        item["label"] = s.devicePreferences[i].label;
        item["color"] = s.devicePreferences[i].color;
    }
    doc["refresh_sec"] = s.refreshSec;
    doc["brightness"] = s.brightness;
    doc["tz_minutes"] = s.tzMinutes;
    doc["night_enabled"] = s.nightEnabled;
    doc["night_start"] = s.nightStart;
    doc["night_end"] = s.nightEnd;
    doc["night_brightness"] = s.nightBrightness;
    doc["invert_display"] = s.invertDisplay;
    doc["show_temperature"] = s.showTemperature;
}

bool Storage::save(const Settings& s) {
    JsonDocument doc;
    encode(doc, s);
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
