#pragma once
#include <Arduino.h>

static constexpr int BESZEL_MAX_HOSTS = 2;

struct BeszelHost {
    char id[16] = "";
    char name[24] = "";
    char status[10] = "";
    int16_t cpu = -1;
    int16_t mem = -1;
    int16_t disk = -1;
    int16_t temp = -1;
    int64_t updated = 0;
};

struct BeszelSnapshot {
    bool valid = false;
    bool fresh = false;
    uint8_t count = 0;
    int64_t bridgeTs = 0;
    uint32_t fetchedAtMs = 0;
    char error[40] = "not fetched";
    BeszelHost hosts[BESZEL_MAX_HOSTS];
};

namespace Beszel {
    bool fetch(const String& url, BeszelSnapshot& out);
    int lastHttpStatus();
}
