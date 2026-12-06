#pragma once
#include <Arduino.h>

static constexpr int BESZEL_MAX_DEVICES = 10;
static constexpr int BESZEL_MAX_NETWORK_ITEMS = 16;

// Visual levels: 0=green, 1=yellow, 2=red/gray, 3=unknown.
struct BeszelDeviceSquare {
    char id[16] = "";
    char name[24] = "";
    uint8_t status = 3;  // online/pending/down/paused or unknown
    uint8_t load = 3;    // green/yellow/red
    uint8_t ram = 3;     // green/yellow/red
    int16_t cpu = -1;
    int16_t loadPct = -1;
    int16_t ramPct = -1;
    int16_t ramTotalMb = -1;
    int64_t netBPS = -1;
};

struct BeszelNetworkPoint {
    float loss = -1;       // percent, -1 missing
    int32_t latency = -1;  // milliseconds, -1 missing
    bool available = false;
    uint8_t level = 3;
};

struct BeszelSnapshot {
    bool valid = false;
    bool fresh = false;
    uint16_t totalDevices = 0;
    uint16_t onlineDevices = 0;
    uint16_t warnDevices = 0;
    uint16_t offlineDevices = 0;
    uint8_t deviceCount = 0;
    BeszelDeviceSquare devices[BESZEL_MAX_DEVICES];
    uint8_t icmpCount = 0;
    uint8_t tcpCount = 0;
    BeszelNetworkPoint icmp[BESZEL_MAX_NETWORK_ITEMS];
    BeszelNetworkPoint tcp[BESZEL_MAX_NETWORK_ITEMS];
    int64_t bridgeTs = 0;
    uint32_t fetchedAtMs = 0;
    uint8_t schema = 1;
    char error[40] = "not fetched";
};

namespace Beszel {
    // Pass a fresh snapshot. The caller retains the last good snapshot on failure.
    bool fetch(const String& url, BeszelSnapshot& out);
    void applyDeviceOrder(BeszelSnapshot& snapshot, const String& order);
    // 比较真正影响显示的字段，忽略 timestamps，避免重复数据触发重绘。
    bool sameContent(const BeszelSnapshot& a, const BeszelSnapshot& b);
    int lastHttpStatus();
}
