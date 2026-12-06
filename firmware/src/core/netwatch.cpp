#include "netwatch.h"
#include "theme.h"
#include <ESP8266WiFi.h>
#include <WiFiUdp.h>
#include <string.h>

namespace {
constexpr uint32_t PROBE_INTERVAL_MS = 5000;    // 探测节奏
constexpr uint32_t OFFLINE_DETECT_MS = 30000;   // 连续失败多久算离线
constexpr uint32_t COUNTDOWN_MS = 30000;        // 发唤醒前的倒计时
constexpr uint32_t WAIT_MS = 300000;            // 单轮等待上限（5 分钟）
constexpr uint32_t RESEND_MS = 15000;           // 等待期间重发间隔
constexpr uint8_t MAX_CYCLES = 2;               // 整轮最多尝试次数
constexpr uint16_t PROBE_PORTS[] = {80, 22};    // 任一端口可连即视为在线
constexpr uint16_t WOL_PORT = 9;
constexpr int MAX_MACS = 4;

bool s_enabled = false;
IPAddress s_target(192, 168, 1, 1);
uint8_t s_macs[MAX_MACS][6];
uint8_t s_macCount = 0;

Netwatch::State s_state = Netwatch::StateOnline;
uint32_t s_lastProbeMs = 0;
uint32_t s_offlineSince = 0;
uint32_t s_stateSince = 0;
uint32_t s_lastSendMs = 0;
uint8_t s_cycles = 1;
uint32_t s_sentPackets = 0;
char s_label[20] = "";
uint16_t s_color = Theme::CORAL;
WiFiUDP s_udp;

int hexNibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// 解析 "AA:BB:CC:DD:EE:FF"，支持逗号或空格分隔的多个 MAC。
uint8_t parseMacs(const String& text, uint8_t out[][6], uint8_t maxCount) {
    uint8_t count = 0;
    const int length = text.length();
    int i = 0;
    while (i < length && count < maxCount) {
        while (i < length && (text[i] == ' ' || text[i] == ',' || text[i] == ';')) ++i;
        uint8_t mac[6];
        bool ok = true;
        for (int byte = 0; byte < 6 && ok; ++byte) {
            while (i < length && (text[i] == ':' || text[i] == '-')) ++i;
            if (i + 1 >= length) { ok = false; break; }
            const int hi = hexNibble(text[i]);
            const int lo = hexNibble(text[i + 1]);
            if (hi < 0 || lo < 0) { ok = false; break; }
            mac[byte] = static_cast<uint8_t>((hi << 4) | lo);
            i += 2;
        }
        // 跳到一个分隔符之后
        while (i < length && text[i] != ',' && text[i] != ';' && text[i] != ' ') ++i;
        if (!ok) break;
        memcpy(out[count++], mac, 6);
    }
    return count;
}

IPAddress parseIp(const String& text) {
    IPAddress address;
    if (!address.fromString(text)) return IPAddress(192, 168, 1, 1);
    if (static_cast<uint32_t>(address) == 0) return IPAddress(192, 168, 1, 1);
    return address;
}

// 目标在线判断：先后尝试常见管理端口，任一连通即认为在线。
bool probe() {
    for (uint16_t port : PROBE_PORTS) {
        WiFiClient client;
        client.setTimeout(800);
        if (client.connect(s_target, port) == 1) {
            client.stop();
            return true;
        }
        client.stop();
    }
    return false;
}

void sendMagicPacket() {
    uint8_t packet[102];
    memset(packet, 0xFF, 6);
    IPAddress subnetBroadcast = WiFi.localIP();
    subnetBroadcast[3] = 255;
    for (uint8_t m = 0; m < s_macCount; ++m) {
        for (int repeat = 0; repeat < 16; ++repeat) {
            memcpy(packet + 6 + repeat * 6, s_macs[m], 6);
        }
        // 同时发往受限广播和子网广播，兼容不同 AP 的广播转发行为。
        for (const IPAddress& destination : {IPAddress(255, 255, 255, 255), subnetBroadcast}) {
            s_udp.beginPacket(destination, WOL_PORT);
            s_udp.write(packet, sizeof(packet));
            s_udp.endPacket();
        }
        ++s_sentPackets;
    }
}

void setLabel(const char* text, uint16_t color) {
    strlcpy(s_label, text, sizeof(s_label));
    s_color = color;
}

void clearLabel() {
    s_label[0] = 0;
}
}  // namespace

void Netwatch::configure(const Settings& settings) {
    s_enabled = settings.wolEnabled;
    s_target = parseIp(settings.pingHost);
    s_macCount = parseMacs(settings.wolMacs, s_macs, MAX_MACS);
    s_state = StateOnline;
    s_offlineSince = 0;
    s_cycles = 1;
    s_lastProbeMs = 0;
    clearLabel();
}

void Netwatch::tick(uint32_t nowMs, bool wifiConnected) {
    if (!s_enabled || s_macCount == 0) {
        if (s_state != StateOnline) {
            s_state = StateOnline;
            clearLabel();
        }
        return;
    }

    if (nowMs - s_lastProbeMs >= PROBE_INTERVAL_MS) {
        s_lastProbeMs = nowMs;
        const bool online = wifiConnected && probe();
        if (online) {
            if (s_offlineSince || s_state != StateOnline) {
                s_state = StateOnline;
                s_offlineSince = 0;
                s_cycles = 1;
                clearLabel();
            }
            return;
        }
        if (s_offlineSince == 0) s_offlineSince = nowMs;
    }

    if (s_state == StateOnline) {
        if (s_offlineSince && nowMs - s_offlineSince >= OFFLINE_DETECT_MS) {
            s_state = StateCounting;
            s_stateSince = nowMs;
        }
        return;
    }

    if (s_state == StateCounting) {
        const uint32_t elapsed = nowMs - s_stateSince;
        if (elapsed >= COUNTDOWN_MS) {
            sendMagicPacket();
            s_state = StateWaking;
            s_stateSince = nowMs;
            s_lastSendMs = nowMs;
            s_cycles = 1;
            setLabel("WAITING 300s", Theme::AMBER);
            return;
        }
        const uint32_t remaining = (COUNTDOWN_MS - elapsed + 999) / 1000;
        char text[8];
        snprintf(text, sizeof(text), "%lu", static_cast<unsigned long>(remaining));
        setLabel(text, Theme::CORAL);
        return;
    }

    if (s_state == StateWaking) {
        if (nowMs - s_lastSendMs >= RESEND_MS) {
            sendMagicPacket();
            s_lastSendMs = nowMs;
        }
        const uint32_t waited = nowMs - s_stateSince;
        if (waited >= WAIT_MS) {
            if (s_cycles < MAX_CYCLES) {
                // 整轮再试一次：继续每 15 秒重发，重新计时 5 分钟
                s_cycles = 2;
                s_stateSince = nowMs;
            } else {
                s_state = StateFailed;
                setLabel("RT FAILED", Theme::CORAL);
                return;
            }
        }
        const uint32_t remaining = (WAIT_MS - (nowMs - s_stateSince) + 999) / 1000;
        char text[20];
        snprintf(text, sizeof(text), "WAITING %lus", static_cast<unsigned long>(remaining));
        setLabel(text, Theme::AMBER);
        return;
    }

    // StateFailed：保持提示，等目标自行恢复后由上面的探测清除。
    setLabel("RT FAILED", Theme::CORAL);
}

const char* Netwatch::label() {
    return s_label[0] ? s_label : nullptr;
}

uint16_t Netwatch::color() {
    return s_color;
}

Netwatch::State Netwatch::state() {
    return s_state;
}

uint32_t Netwatch::sentPackets() {
    return s_sentPackets;
}
