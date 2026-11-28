#include "beszel.h"
#include <ArduinoJson.h>
#include <ESP8266HTTPClient.h>
#include <ESP8266WiFi.h>
#include <time.h>
#include <math.h>

static int s_lastHttp = 0;

static int16_t roundPct(JsonVariant value) {
    if (value.isNull()) return -1;
    float f = value.as<float>();
    if (!isfinite(f)) return -1;
    if (f < 0) f = 0;
    if (f > 999) f = 999;
    return (int16_t)lroundf(f);
}

static void copyTruncated(char* dst, size_t dstSize, const char* src) {
    if (!dst || dstSize == 0) return;
    if (!src) src = "";
    strncpy(dst, src, dstSize - 1);
    dst[dstSize - 1] = 0;
}

bool Beszel::fetch(const String& url, BeszelSnapshot& out) {
    s_lastHttp = 0;
    out.valid = false;
    out.fresh = false;
    out.count = 0;
    out.error[0] = 0;

    if (WiFi.status() != WL_CONNECTED) {
        copyTruncated(out.error, sizeof(out.error), "wifi offline");
        return false;
    }
    if (!url.startsWith("http://")) {
        copyTruncated(out.error, sizeof(out.error), "http url required");
        return false;
    }

    WiFiClient client;
    HTTPClient http;
    http.setTimeout(4500);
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

    JsonDocument doc;
    const DeserializationError err = deserializeJson(doc, http.getStream());
    http.end();
    if (err) {
        copyTruncated(out.error, sizeof(out.error), "bad bridge json");
        return false;
    }

    out.bridgeTs = doc["ts"] | 0LL;
    out.fresh = doc["fresh"] | false;
    JsonArray hosts = doc["hosts"].as<JsonArray>();
    if (hosts.isNull()) {
        copyTruncated(out.error, sizeof(out.error), "hosts missing");
        return false;
    }

    for (JsonObject h : hosts) {
        if (out.count >= BESZEL_MAX_HOSTS) break;
        BeszelHost& dst = out.hosts[out.count];
        copyTruncated(dst.id, sizeof(dst.id), h["id"] | "");
        copyTruncated(dst.name, sizeof(dst.name), h["name"] | "");
        copyTruncated(dst.status, sizeof(dst.status), h["status"] | "");
        dst.cpu = roundPct(h["cpu"]);
        dst.mem = roundPct(h["mem"]);
        dst.disk = roundPct(h["disk"]);
        dst.temp = roundPct(h["temp"]);
        dst.updated = h["updated"] | 0LL;
        out.count++;
    }

    out.valid = out.count > 0;
    out.fetchedAtMs = millis();
    if (!out.valid) {
        copyTruncated(out.error, sizeof(out.error), "no hosts");
        return false;
    }

    // If NTP has not succeeded, the authenticated bridge timestamp is a safe fallback.
    if (out.bridgeTs > 1000000000LL && time(nullptr) < 1000000000L) {
        timeval tv = { (time_t)out.bridgeTs, 0 };
        settimeofday(&tv, nullptr);
    }
    return true;
}

int Beszel::lastHttpStatus() {
    return s_lastHttp;
}
