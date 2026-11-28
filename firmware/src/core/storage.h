#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>

struct Settings {
    String wifiSSID;
    String wifiPass;
    String bridgeUrl = "http://192.168.1.1:8092/v1/snapshot";
    uint16_t refreshSec = 30;
    uint8_t brightness = 80;
    int16_t tzMinutes = 480;
    bool invertDisplay = true;
    bool showTemperature = true;
};

namespace Storage {
    void begin();
    Settings load();
    void normalize(Settings& s);
    bool save(const Settings& s);
    void factoryReset();
}
