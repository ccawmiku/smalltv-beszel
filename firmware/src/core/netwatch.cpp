#include "netwatch.h"
#include "storage.h"
#include "theme.h"
#include "wol_policy.h"
#include <ESP8266WiFi.h>
#include <WiFiUdp.h>
#include <string.h>

namespace {
constexpr uint32_t PROBE_MS = 5000;
constexpr uint16_t TCP_TIMEOUT_MS = 250;
constexpr uint16_t PORTS[] = {80, 22};
constexpr uint16_t WOL_PORT = 9;

Wol::Policy policy;
bool enabled = false;
bool haveProbe = false;
bool online = false;
uint32_t probeAt = 0;
uint32_t packetsSent = 0;
IPAddress target;
uint8_t macs[Netwatch::MaxMacs][6]{};
uint8_t macCount = 0;

int hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

bool space(char c) { return c == ' ' || c == '\t'; }

bool probe() {
    for (const uint16_t port : PORTS) {
        WiFiClient tcp;
        tcp.setTimeout(TCP_TIMEOUT_MS);
        if (tcp.connect(target, port)) {
            tcp.stop();
            return true;
        }
    }
    return false;
}

void sendPackets() {
    WiFiUDP udp;
    const IPAddress global(255, 255, 255, 255);
    const IPAddress mask = WiFi.subnetMask();
    const IPAddress local = WiFi.localIP();
    const IPAddress subnet(static_cast<uint32_t>(local) | ~static_cast<uint32_t>(mask));
    uint8_t packet[102];
    memset(packet, 0xFF, 6);
    for (uint8_t i = 0; i < macCount; ++i) {
        for (uint8_t j = 0; j < 16; ++j) memcpy(packet + 6 + j * 6, macs[i], 6);
        for (const IPAddress& destination : {global, subnet}) {
            if (!udp.beginPacket(destination, WOL_PORT)) continue;
            if (udp.write(packet, sizeof(packet)) == sizeof(packet) && udp.endPacket()) ++packetsSent;
            if (subnet == global || static_cast<uint32_t>(mask) == 0) break;
        }
    }
}
}  // namespace

bool Netwatch::validTarget(const char* text) {
    IPAddress ip;
    return strlen(text) <= 15 && ip.fromString(text) && ip[0] > 0 && ip[0] < 224
        && ip[0] != 127;
}

uint8_t Netwatch::parseMacs(const char* text, uint8_t (&out)[MaxMacs][6]) {
    if (strlen(text) > MaxMacText) return 0;
    uint8_t count = 0;
    const char* p = text;
    while (true) {
        while (space(*p)) ++p;
        if (count == MaxMacs) return 0;
        for (uint8_t i = 0; i < 6; ++i) {
            const int hi = hex(*p);
            if (hi < 0) return 0;
            const int lo = hex(*++p);
            if (lo < 0) return 0;
            out[count][i] = static_cast<uint8_t>(hi * 16 + lo);
            ++p;
            if (i < 5) {
                if (*p != ':') return 0;
                ++p;
            }
        }
        const uint8_t zero[6]{};
        if ((out[count][0] & 1U) || memcmp(out[count], zero, 6) == 0) return 0;
        for (uint8_t i = 0; i < count; ++i) {
            if (memcmp(out[i], out[count], 6) == 0) return 0;
        }
        ++count;
        while (space(*p)) ++p;
        if (!*p) return count;
        if (*p++ != ',') return 0;
    }
}

void Netwatch::configure(const Settings& settings) {
    uint8_t parsed[MaxMacs][6]{};
    const uint8_t count = parseMacs(settings.wolMacs.c_str(), parsed);
    IPAddress ip;
    const bool valid = validTarget(settings.pingHost.c_str()) && ip.fromString(settings.pingHost.c_str());
    const bool active = settings.wolEnabled && count && valid;
    if (enabled == active && target == ip && macCount == count && !memcmp(macs, parsed, sizeof(macs))) return;
    enabled = active;
    target = ip;
    memcpy(macs, parsed, sizeof(macs));
    macCount = count;
    haveProbe = false;
    policy = Wol::Policy{};
}

void Netwatch::tick(bool wifiConnected) {
    if (!enabled) return;
    if (!wifiConnected) {
        // Recheck the target after reassociation without resetting this round.
        haveProbe = false;
        return;
    }
    const uint32_t now = millis();
    if (!haveProbe || now - probeAt >= PROBE_MS || policy.sendDue(now)) {
        online = probe();
        probeAt = millis();
        haveProbe = true;
    }
    if (policy.update(millis(), online)) sendPackets();
}

const char* Netwatch::state() {
    if (!enabled) return "disabled";
    switch (policy.phase()) {
        case Wol::Phase::Online: return "online";
        case Wol::Phase::Checking: return "checking";
        case Wol::Phase::Countdown:
        case Wol::Phase::Zero: return "countdown";
        case Wol::Phase::Waiting: return "waiting";
        case Wol::Phase::Failed: return "failed";
    }
    return "online";
}

uint32_t Netwatch::sentPackets() { return packetsSent; }

void Netwatch::label(char (&text)[16], uint16_t& color) {
    text[0] = '\0';
    color = Theme::CORAL;
    const uint32_t now = millis();
    switch (policy.phase()) {
        case Wol::Phase::Countdown:
        case Wol::Phase::Zero:
            snprintf(text, sizeof(text), "%u", static_cast<unsigned>(policy.remaining(now)));
            break;
        case Wol::Phase::Waiting:
            color = Theme::AMBER;
            if (policy.elapsed(now) < 700) strlcpy(text, "WOL", sizeof(text));
            else snprintf(text, sizeof(text), "WAITING %us", static_cast<unsigned>(policy.remaining(now)));
            break;
        case Wol::Phase::Failed: strlcpy(text, "RT FAILED", sizeof(text)); break;
        default: break;
    }
}
