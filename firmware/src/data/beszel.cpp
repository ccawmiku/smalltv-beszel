#include "beszel.h"
#include "display.h"
#include <ArduinoJson.h>
#include <ESP8266HTTPClient.h>
#include <ESP8266WiFi.h>
#include <time.h>
#include <math.h>
#include <memory>

static constexpr int MAX_BRIDGE_BYTES = 8192;
static int s_lastHttp = 0;

static int16_t roundedMetric(JsonVariant value) {
    if (value.isNull()) return -1;
    const float f = value.as<float>();
    if (!isfinite(f) || f < 0) return -1;
    return (int16_t)lroundf(min(f, 999.0f));
}

static uint8_t visualLevel(JsonVariant value) {
    if (value.isNull()) return 3;
    const int level = value.as<int>();
    return level >= 0 && level <= 3 ? (uint8_t)level : 3;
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
    if (worst >= 80) return 2;
    if (worst >= 60) return 1;
    return 0;
}

static uint8_t hostRamLevel(const JsonObject& host) {
    const float mem = host["mem"] | -1.0f;
    if (mem < 0) return 3;
    if (mem >= 80) return 2;
    if (mem >= 60) return 1;
    return 0;
}

static uint8_t hostStatusLevel(const char* status) {
    if (!status || !status[0]) return 3;
    if (!strcasecmp(status, "up")) return 0;
    if (!strcasecmp(status, "down") || !strcasecmp(status, "paused")) return 2;
    return 1;
}

static void parseNetworkArray(JsonArray array, BeszelNetworkPoint* out, uint8_t& count) {
    count = 0;
    if (array.isNull()) return;
    for (JsonObject item : array) {
        if (count >= BESZEL_MAX_NETWORK_ITEMS) break;
        out[count].loss = roundedMetric(item["loss"]);
        out[count].latency = roundedMetric(item["latency"]);
        if (out[count].loss > 100) out[count].loss = 100;
        count++;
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
    for (JsonObject item : items) {
        if (out.deviceCount >= BESZEL_MAX_DEVICES) break;
        BeszelDeviceSquare& dst = out.devices[out.deviceCount++];
        dst.status = visualLevel(item["s"]);
        dst.load = visualLevel(item["l"]);
        dst.ram = visualLevel(item["r"]);
    }
    return out.deviceCount > 0;
}

static bool parseLegacyHosts(JsonArray hosts, BeszelSnapshot& out) {
    if (hosts.isNull()) return false;
    out.deviceCount = 0;
    for (JsonObject host : hosts) {
        if (out.deviceCount >= BESZEL_MAX_DEVICES) break;
        BeszelDeviceSquare& dst = out.devices[out.deviceCount++];
        dst.status = hostStatusLevel(host["status"] | "");
        dst.load = hostLoadLevel(host);
        dst.ram = hostRamLevel(host);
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

    // VT323-86 has a large glyph cache. Release it before allocating the HTTP
    // and JSON buffers; the next minute redraw reloads it from LittleFS.
    Display::releaseFont();

    WiFiClient client;
    HTTPClient http;
    http.setTimeout(6000);
    http.setReuse(false);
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
    const uint32_t deadline = millis() + 6000;
    while (received < (size_t)contentLength && millis() < deadline) {
        const int available = stream.available();
        if (available <= 0) {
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
        parseNetworkArray(doc["network"]["icmp"].as<JsonArray>(), out.icmp, out.icmpCount);
        parseNetworkArray(doc["network"]["tcp"].as<JsonArray>(), out.tcp, out.tcpCount);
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

    if (out.bridgeTs > 1000000000LL && time(nullptr) < 1000000000L) {
        timeval tv = { (time_t)out.bridgeTs, 0 };
        settimeofday(&tv, nullptr);
    }
    return true;
}

int Beszel::lastHttpStatus() {
    return s_lastHttp;
}
