#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include "config.h"

struct DevicePreference {
    char id[16] = "";
    char label[3] = "";
    uint8_t color = 0;
};

struct Settings {
    String wifiSSID;
    String wifiPass;
    String webPassword;
    String bridgeUrl = "http://192.168.1.1:8092/v1/snapshot";
    String deviceOrder;
    DevicePreference devicePreferences[10];
    uint8_t devicePreferenceCount = 0;
    uint16_t refreshSec = DEFAULT_REFRESH_SEC;
    uint8_t brightness = DEFAULT_BRIGHTNESS;
    int16_t tzMinutes = DEFAULT_TZ_MINUTES;
    bool nightEnabled = false;
    uint16_t nightStart = 23 * 60;
    uint16_t nightEnd = 7 * 60;
    uint8_t nightBrightness = 15;
    bool invertDisplay = true;
    bool showTemperature = true;
    uint8_t rotateSec = 5;      // 高亮轮换间隔：1/3/5/10 秒
    uint8_t statusColors[5] = {0, 1, 2, 3, 4};  // 状态颜色对应的调色板索引（0–9）
    bool wolEnabled = false;
    String pingHost = "192.168.1.1";
    String wolMacs = "50:D2:F5:AA:BB:C0, 4C:36:4E:45:F8:17";
};

namespace Storage {
    void begin();
    Settings load();
    void normalize(Settings& s);
    bool applyRotateSec(JsonVariantConst value, Settings& s);
    bool applyStatusColors(JsonVariantConst value, Settings& s);
    bool applyWakeSettings(JsonVariantConst enabled, JsonVariantConst host, JsonVariantConst macs, Settings& s);
    bool validWebPassword(const String& password);
    void encode(JsonDocument& doc, const Settings& s);
    bool save(const Settings& s);
    bool backup(const JsonDocument& doc);
    void factoryReset();
}
