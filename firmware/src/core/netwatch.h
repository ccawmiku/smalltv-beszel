#pragma once
#include <stdint.h>

struct Settings;

namespace Netwatch {
    constexpr uint8_t MaxMacs = 8;
    constexpr uint16_t MaxMacText = MaxMacs * 18 + 16;
    bool validTarget(const char* text);
    uint8_t parseMacs(const char* text, uint8_t (&macs)[MaxMacs][6]);
    void configure(const Settings& settings);
    void tick(bool wifiConnected);
    const char* state();
    uint32_t sentPackets();
    void label(char (&text)[16], uint16_t& color);
}
