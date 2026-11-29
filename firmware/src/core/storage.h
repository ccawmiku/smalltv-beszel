#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include "config.h"

struct Settings {
    String wifiSSID;
    String wifiPass;
    String webPassword;
    String bridgeUrl = "http://192.168.1.1:8092/v1/snapshot";
    uint16_t refreshSec = DEFAULT_REFRESH_SEC;
    uint8_t brightness = DEFAULT_BRIGHTNESS;
    int16_t tzMinutes = DEFAULT_TZ_MINUTES;
    bool nightEnabled = false;
    uint16_t nightStart = 23 * 60;
    uint16_t nightEnd = 7 * 60;
    uint8_t nightBrightness = 15;
    bool invertDisplay = true;
    bool showTemperature = true;
};

namespace Storage {
    void begin();
    Settings load();
    void normalize(Settings& s);
    bool validWebPassword(const String& password);
    void encode(JsonDocument& doc, const Settings& s);
    bool save(const Settings& s);
    void factoryReset();
}
