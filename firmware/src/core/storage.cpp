#include "storage.h"
#include "config.h"
#include "netwatch.h"
#include <LittleFS.h>
#include <EEPROM.h>
#include <stdint.h>
static constexpr const char* CFG_PATH = "/config.json";
static constexpr size_t EEPROM_BYTES = 4096;
static constexpr uint8_t BACKUP_MAGIC[4] = {'S','T','V','1'};
static constexpr size_t BACKUP_HEADER = 10;

static uint32_t checksum(const uint8_t* bytes, size_t length) {
    uint32_t value = 2166136261UL;
    for (size_t i = 0; i < length; ++i) value = (value ^ bytes[i]) * 16777619UL;
    return value;
}

static bool readBackup(JsonDocument& doc) {
    EEPROM.begin(EEPROM_BYTES);
    bool valid = true;
    for (size_t i = 0; i < sizeof(BACKUP_MAGIC); ++i) valid &= EEPROM.read(i) == BACKUP_MAGIC[i];
    const size_t length = EEPROM.read(4) | (static_cast<size_t>(EEPROM.read(5)) << 8);
    const uint32_t expected = static_cast<uint32_t>(EEPROM.read(6))
        | (static_cast<uint32_t>(EEPROM.read(7)) << 8)
        | (static_cast<uint32_t>(EEPROM.read(8)) << 16)
        | (static_cast<uint32_t>(EEPROM.read(9)) << 24);
    if (length == 0 || length > EEPROM_BYTES - BACKUP_HEADER) valid = false;
    String json;
    if (valid) {
        json.reserve(length);
        for (size_t i = 0; i < length; ++i) json += static_cast<char>(EEPROM.read(BACKUP_HEADER + i));
        valid = checksum(reinterpret_cast<const uint8_t*>(json.c_str()), length) == expected
            && !deserializeJson(doc, json)
            && doc.is<JsonObject>()
            && strcmp(doc["schema"] | "", "smalltv-beszel/1") == 0;
    }
    EEPROM.end();
    return valid;
}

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

static bool validRotateSec(int seconds) {
    return seconds == 1 || seconds == 3 || seconds == 5 || seconds == 10;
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
    if (!validRotateSec(s.rotateSec)) s.rotateSec = Settings{}.rotateSec;
    for (size_t i = 0; i < sizeof(s.statusColors); ++i) {
        if (s.statusColors[i] > 9) s.statusColors[i] = static_cast<uint8_t>(i);
    }
}

bool Storage::applyRotateSec(JsonVariantConst value, Settings& s) {
    if (value.isUnbound()) return true;
    if (!value.is<int>()) return false;
    const int seconds = value.as<int>();
    if (!validRotateSec(seconds)) return false;
    s.rotateSec = static_cast<uint8_t>(seconds);
    return true;
}

bool Storage::applyStatusColors(JsonVariantConst value, Settings& s) {
    if (value.isUnbound()) return true;
    const JsonArrayConst items = value.as<JsonArrayConst>();
    uint8_t colors[sizeof(s.statusColors)];
    if (items.size() != sizeof(colors)) return false;
    size_t i = 0;
    for (JsonVariantConst item : items) {
        if (!item.is<int>()) return false;
        const int color = item.as<int>();
        if (color < 0 || color > 9) return false;
        colors[i++] = static_cast<uint8_t>(color);
    }
    memcpy(s.statusColors, colors, sizeof(colors));
    return true;
}

bool Storage::applyWakeSettings(JsonVariantConst enabled, JsonVariantConst host, JsonVariantConst macs, Settings& s) {
    if (!enabled.isUnbound() && !enabled.is<bool>()) return false;
    if (!host.isUnbound() && (!host.is<const char*>() || !Netwatch::validTarget(host.as<const char*>()))) return false;
    if (!macs.isUnbound()) {
        uint8_t parsed[Netwatch::MaxMacs][6];
        if (!macs.is<const char*>() || !Netwatch::parseMacs(macs.as<const char*>(), parsed)) return false;
    }
    if (!enabled.isUnbound()) s.wolEnabled = enabled.as<bool>();
    if (!host.isUnbound()) s.pingHost = host.as<const char*>();
    if (!macs.isUnbound()) s.wolMacs = macs.as<const char*>();
    return true;
}

Settings Storage::load() {
    Settings s;
    File f = LittleFS.open(CFG_PATH, "r");
    JsonDocument doc;
    bool validConfig = false;
    if (f) {
        const auto err = deserializeJson(doc, f);
        f.close();
        validConfig = !err && doc.is<JsonObject>()
            && strcmp(doc["schema"] | "", "smalltv-beszel/1") == 0;
    }
    if (!validConfig) {
        doc.clear();
        if (!readBackup(doc)) return s;
        File restored = LittleFS.open("/config.tmp", "w");
        if (restored) {
            serializeJson(doc, restored);
            restored.close();
            LittleFS.rename("/config.tmp", CFG_PATH);
        }
    }
    const char* schema = doc["schema"] | "";
    if (strcmp(schema, "smalltv-beszel/1") != 0) return s;
    JsonDocument backupDoc;
    if (!readBackup(backupDoc)) backup(doc);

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
    applyRotateSec(doc["rotate_sec"], s);
    applyStatusColors(doc["status_colors"], s);
    applyWakeSettings(doc["wol_enabled"], doc["ping_host"], doc["wol_macs"], s);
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
    doc["rotate_sec"] = s.rotateSec;
    doc["wol_enabled"] = s.wolEnabled;
    doc["ping_host"] = s.pingHost;
    doc["wol_macs"] = s.wolMacs;
    JsonArray statusColors = doc["status_colors"].to<JsonArray>();
    for (uint8_t color : s.statusColors) statusColors.add(color);
}

bool Storage::backup(const JsonDocument& doc) {
    String json;
    if (serializeJson(doc, json) == 0 || json.length() > EEPROM_BYTES - BACKUP_HEADER) return false;
    EEPROM.begin(EEPROM_BYTES);
    for (size_t i = 0; i < EEPROM_BYTES; ++i) EEPROM.write(i, 0xFF);
    for (size_t i = 0; i < sizeof(BACKUP_MAGIC); ++i) EEPROM.write(i, BACKUP_MAGIC[i]);
    const size_t length = json.length();
    EEPROM.write(4, length & 0xFF);
    EEPROM.write(5, (length >> 8) & 0xFF);
    const uint32_t sum = checksum(reinterpret_cast<const uint8_t*>(json.c_str()), length);
    for (uint8_t i = 0; i < 4; ++i) EEPROM.write(6 + i, (sum >> (i * 8)) & 0xFF);
    for (size_t i = 0; i < length; ++i) EEPROM.write(BACKUP_HEADER + i, json[i]);
    const bool ok = EEPROM.commit();
    EEPROM.end();
    return ok;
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
    if (!LittleFS.rename("/config.tmp", CFG_PATH)) return false;
    backup(doc);
    return true;
}

void Storage::factoryReset() {
    LittleFS.remove(CFG_PATH);
    EEPROM.begin(EEPROM_BYTES);
    for (size_t i = 0; i < sizeof(BACKUP_MAGIC); ++i) EEPROM.write(i, 0xFF);
    EEPROM.commit();
    EEPROM.end();
}
