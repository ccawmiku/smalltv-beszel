#include "beszel.h"
#include "display.h"
#include "lamps.h"
#include "local_clock.h"
#include <ArduinoJson.h>
#include <ESP8266HTTPClient.h>
#include <ESP8266WiFi.h>
#include <time.h>
#include <math.h>
#include <memory>

static constexpr int MAX_BRIDGE_BYTES = 8192;
static int s_lastHttp = 0;

static float readMetric(JsonVariant value) {
    if (value.isNull()) return -1;
    const float f = value.as<float>();
    if (!isfinite(f) || f < 0) return -1;
    return f;
}

static int16_t cpuPercent(JsonVariant value) {
    const float cpu = readMetric(value);
    return cpu >= 0 && cpu <= 100 ? lroundf(cpu) : -1;
}

static uint8_t visualLevel(JsonVariant value, uint8_t fallback = Lamps::Gray) {
    if (value.isNull()) return fallback;
    const int level = value.as<int>();
    return level >= 0 && level <= Lamps::Gray ? (uint8_t)level : fallback;
}

static void copyTruncated(char* dst, size_t dstSize, const char* src) {
    if (!dst || !dstSize) return;
    if (!src) src = "";
    strncpy(dst, src, dstSize - 1);
    dst[dstSize - 1] = 0;
}

static uint8_t hostLoadLevel(const JsonObject& host) {
    const float cpu = host["cpu"] | -1.0f;
    const float mem = host["mem"] | -1.0f;
    const float disk = host["disk"] | -1.0f;
    const float worst = max(cpu, max(mem, disk));
    if (worst < 0) return 3;
    if (worst >= 90) return 2;
    if (worst >= 65) return 1;
    return 0;
}

static uint8_t hostRamLevel(const JsonObject& host) {
    const float mem = host["mem"] | -1.0f;
    if (mem < 0) return 3;
    if (mem >= 90) return 2;
    if (mem >= 65) return 1;
    return 0;
}

static uint8_t hostStatusLevel(const char* status) {
    if (!strcasecmp(status, "up") || !strcasecmp(status, "online")) return Lamps::Green;
    if (!strcasecmp(status, "down") || !strcasecmp(status, "offline")) return Lamps::Red;
    if (!strcasecmp(status, "pending") || !strcasecmp(status, "warn")
        || !strcasecmp(status, "warning") || !strcasecmp(status, "degraded")) return Lamps::Yellow;
    return Lamps::Gray;
}

static void parseNetworkArray(JsonArray array, BeszelNetworkPoint* out, uint8_t& count, bool tcp) {
    count = 0;
    if (array.isNull()) return;
    for (JsonObject item : array) {
        if (count >= BESZEL_MAX_NETWORK_ITEMS) break;
        BeszelNetworkPoint& point = out[count++];
        point.loss = readMetric(item["loss"]);
        if (point.loss > 100) point.loss = -1;
        point.latency = lroundf(min(readMetric(item["latency"]), 60000.0f));
        point.available = item["ok"] | (point.latency > 0 || point.loss > 0);
        point.level = visualLevel(item["v"], Lamps::probe(point.available, point.loss, point.latency, tcp));
    }
}

static bool parseDevices(JsonObject devices, BeszelSnapshot& out) {
    if (devices.isNull()) return false;
    out.totalDevices = devices["total"] | 0;
    out.onlineDevices = devices["online"] | 0;
    out.warnDevices = devices["warn"] | 0;
    out.offlineDevices = devices["offline"] | 0;

    JsonArray items = devices["items"].as<JsonArray>();
    if (items.isNull()) return false;
    out.deviceCount = 0;
    uint8_t sourceIndex = 0;
    for (JsonObject item : items) {
        if (out.deviceCount >= BESZEL_MAX_DEVICES) break;
        BeszelDeviceSquare& dst = out.devices[out.deviceCount++];
        const char* id = item["id"] | "";
        const char* name = item["name"] | "";
        if (!id[0]) snprintf(dst.id, sizeof(dst.id), "slot-%u", static_cast<unsigned>(sourceIndex + 1));
        else strlcpy(dst.id, id, sizeof(dst.id));
        if (!name[0]) snprintf(dst.name, sizeof(dst.name), "设备%u", static_cast<unsigned>(sourceIndex + 1));
        else strlcpy(dst.name, name, sizeof(dst.name));
        ++sourceIndex;
        dst.status = visualLevel(item["s"]);
        dst.load = visualLevel(item["l"]);
        dst.ram = visualLevel(item["r"]);
        dst.cpu = cpuPercent(item["c"]);
        dst.loadPct = item["lp"].is<int>() ? cpuPercent(item["lp"]) : -1;
        dst.ramPct = item["rp"].is<int>() ? cpuPercent(item["rp"]) : -1;
        dst.ramTotalMb = item["rm"].is<int>() ? static_cast<int16_t>(item["rm"].as<int>()) : -1;
        dst.netBPS = item["b"] | -1LL;
    }
    return out.deviceCount > 0;
}

static bool parseLegacyHosts(JsonArray hosts, BeszelSnapshot& out) {
    if (hosts.isNull()) return false;
    out.deviceCount = 0;
    for (JsonObject host : hosts) {
        if (out.deviceCount >= BESZEL_MAX_DEVICES) break;
        BeszelDeviceSquare& dst = out.devices[out.deviceCount++];
        const char* id = host["id"] | "";
        const char* name = host["name"] | "";
        strlcpy(dst.id, id, sizeof(dst.id));
        strlcpy(dst.name, name, sizeof(dst.name));
        dst.status = hostStatusLevel(host["status"] | "");
        dst.load = hostLoadLevel(host);
        dst.ram = hostRamLevel(host);
        dst.cpu = cpuPercent(host["cpu"]);
    }
    out.totalDevices = out.deviceCount;
    out.onlineDevices = 0;
    out.warnDevices = 0;
    out.offlineDevices = 0;
    for (uint8_t i = 0; i < out.deviceCount; ++i) {
        if (out.devices[i].status == 0) out.onlineDevices++;
        else if (out.devices[i].status == 1) out.warnDevices++;
        else out.offlineDevices++;
    }
    return out.deviceCount > 0;
}

bool Beszel::fetch(const String& url, BeszelSnapshot& out) {
    s_lastHttp = 0;
    const BeszelSnapshot previous = out;
    out = BeszelSnapshot();
    out.bridgeTs = previous.bridgeTs;
    out.fetchedAtMs = previous.fetchedAtMs;

    if (WiFi.status() != WL_CONNECTED) {
        copyTruncated(out.error, sizeof(out.error), "wifi offline");
        return false;
    }
    if (!url.startsWith("http://")) {
        copyTruncated(out.error, sizeof(out.error), "http url required");
        return false;
    }

    // VT323-86 的字体缓存约 103 KB，卸载后下次整点重绘要重新从 LittleFS 读入。
    // 只有在堆确实吃紧时才卸载，避免每次拉取都做一次大块读写。
    if (ESP.getFreeHeap() < 24000) Display::releaseFont();

    WiFiClient client;
    HTTPClient http;
    // 短超时：长阻塞会让 Wi-Fi 协议栈得不到服务，链路掉线后页面也跟着卡死。
    http.setTimeout(1200);
    http.setReuse(false);
    client.setTimeout(1200);
    if (!http.begin(client, url)) {
        copyTruncated(out.error, sizeof(out.error), "bad bridge url");
        return false;
    }

    const int code = http.GET();
    s_lastHttp = code;
    if (code != HTTP_CODE_OK) {
        http.end();
        snprintf(out.error, sizeof(out.error), "bridge http %d", code);
        return false;
    }

    const int contentLength = http.getSize();
    if (contentLength <= 0 || contentLength > MAX_BRIDGE_BYTES) {
        http.end();
        copyTruncated(out.error, sizeof(out.error), "bridge size rejected");
        return false;
    }

    std::unique_ptr<char[]> payload(new char[contentLength + 1]);
    if (!payload) {
        http.end();
        copyTruncated(out.error, sizeof(out.error), "bridge oom");
        return false;
    }

    WiFiClient& stream = http.getStream();
    size_t received = 0;
    const uint32_t deadline = millis() + 1200;
    while (received < (size_t)contentLength && millis() < deadline) {
        const int available = stream.available();
        if (available <= 0) {
            // 让出 CPU 并喂看门狗，避免长时间阻塞触发 WDT 复位
            ESP.wdtFeed();
            yield();
            delay(1);
            continue;
        }
        const size_t want = min<size_t>((size_t)available, (size_t)contentLength - received);
        const int n = stream.readBytes(payload.get() + received, want);
        if (n <= 0) break;
        received += (size_t)n;
    }
    http.end();
    if (received != (size_t)contentLength) {
        copyTruncated(out.error, sizeof(out.error), "bridge short body");
        return false;
    }
    payload[contentLength] = 0;

    JsonDocument doc;
    const DeserializationError err = deserializeJson(doc, payload.get(), (size_t)contentLength);
    if (err) {
        copyTruncated(out.error, sizeof(out.error), "bad bridge json");
        return false;
    }

    out.schema = doc["schema"] | 1;
    out.bridgeTs = doc["ts"] | 0LL;
    out.fresh = doc["fresh"] | false;

    const bool parsedDevices = parseDevices(doc["devices"].as<JsonObject>(), out);
    if (parsedDevices) {
        parseNetworkArray(doc["network"]["icmp"].as<JsonArray>(), out.icmp, out.icmpCount, false);
        parseNetworkArray(doc["network"]["tcp"].as<JsonArray>(), out.tcp, out.tcpCount, true);
    } else if (!parseLegacyHosts(doc["hosts"].as<JsonArray>(), out)) {
        copyTruncated(out.error, sizeof(out.error), "devices missing");
        return false;
    }

    out.valid = out.deviceCount > 0;
    out.fetchedAtMs = millis();
    if (!out.valid) {
        copyTruncated(out.error, sizeof(out.error), "no devices");
        return false;
    }

    if (out.bridgeTs > LocalClock::MIN_EPOCH && time(nullptr) <= LocalClock::MIN_EPOCH) {
        timeval tv = { (time_t)out.bridgeTs, 0 };
        settimeofday(&tv, nullptr);
    }
    return true;
}

void Beszel::applyDeviceOrder(BeszelSnapshot& snapshot, const String& order) {
    if (snapshot.deviceCount < 2 || order.isEmpty()) return;
    bool used[BESZEL_MAX_DEVICES] = {};
    BeszelDeviceSquare sorted[BESZEL_MAX_DEVICES];
    uint8_t count = 0;
    int start = 0;
    while (start < static_cast<int>(order.length()) && count < snapshot.deviceCount) {
        const int comma = order.indexOf(',', start);
        const int end = comma < 0 ? order.length() : comma;
        const String wanted = order.substring(start, end);
        for (uint8_t i = 0; i < snapshot.deviceCount; ++i) {
            if (!used[i] && snapshot.devices[i].id[0] && wanted == snapshot.devices[i].id) {
                sorted[count++] = snapshot.devices[i];
                used[i] = true;
                break;
            }
        }
        if (comma < 0) break;
        start = comma + 1;
    }
    for (uint8_t i = 0; i < snapshot.deviceCount; ++i) {
        if (!used[i]) sorted[count++] = snapshot.devices[i];
    }
    for (uint8_t i = 0; i < snapshot.deviceCount; ++i) snapshot.devices[i] = sorted[i];
}

bool Beszel::sameContent(const BeszelSnapshot& a, const BeszelSnapshot& b) {
    if (!a.valid || !b.valid) return false;
    if (a.deviceCount != b.deviceCount || a.icmpCount != b.icmpCount || a.tcpCount != b.tcpCount) {
        return false;
    }
    if (a.totalDevices != b.totalDevices || a.onlineDevices != b.onlineDevices
        || a.warnDevices != b.warnDevices || a.offlineDevices != b.offlineDevices) {
        return false;
    }
    for (uint8_t i = 0; i < a.deviceCount; ++i) {
        const BeszelDeviceSquare& x = a.devices[i];
        const BeszelDeviceSquare& y = b.devices[i];
        if (strcmp(x.id, y.id) != 0 || x.status != y.status || x.load != y.load
            || x.ram != y.ram || x.cpu != y.cpu || x.loadPct != y.loadPct
            || x.ramPct != y.ramPct || x.ramTotalMb != y.ramTotalMb || x.netBPS != y.netBPS) {
            return false;
        }
    }
    for (uint8_t i = 0; i < a.icmpCount; ++i) {
        if (a.icmp[i].level != b.icmp[i].level) return false;
    }
    for (uint8_t i = 0; i < a.tcpCount; ++i) {
        if (a.tcp[i].level != b.tcp[i].level) return false;
    }
    return true;
}

int Beszel::lastHttpStatus() {
    return s_lastHttp;
}
