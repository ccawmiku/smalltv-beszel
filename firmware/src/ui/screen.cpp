#include "screen.h"
#include "config.h"
#include "display.h"
#include "theme.h"
#include <time.h>
#include <math.h>
#include <string.h>
#include <strings.h>

namespace {
constexpr uint8_t GLYPH_W = 5;
constexpr uint8_t GLYPH_H = 7;
constexpr uint8_t SCALE = 7;
constexpr int PIXEL = GLYPH_W * SCALE;       // 35
constexpr int CELL_W = 42;
constexpr int CELL_H = 58;
constexpr int CLOCK_Y = 22;
constexpr int GLYPH_X_INSET = (CELL_W - PIXEL) / 2;
constexpr int GLYPH_Y_INSET = (CELL_H - GLYPH_H * SCALE) / 2;

constexpr int DIGIT_X[4] = {18, 61, 135, 178};
constexpr int COLON_X = 116;
constexpr int COLON_DOT_Y[2] = {CLOCK_Y + 14, CLOCK_Y + 35};
constexpr int COLON_DOT = 7;

// Five-pixel-wide, seven-row-high digits. Each row uses the low five bits.
const uint8_t DIGITS[10][GLYPH_H] = {
    {0b01110, 0b10001, 0b10011, 0b10101, 0b11001, 0b10001, 0b01110}, // 0
    {0b00100, 0b01100, 0b00100, 0b00100, 0b00100, 0b00100, 0b01110}, // 1
    {0b01110, 0b10001, 0b00001, 0b00010, 0b00100, 0b01000, 0b11111}, // 2
    {0b11110, 0b00001, 0b00001, 0b01110, 0b00001, 0b00001, 0b11110}, // 3
    {0b00010, 0b00110, 0b01010, 0b10010, 0b11111, 0b00010, 0b00010}, // 4
    {0b11111, 0b10000, 0b10000, 0b11110, 0b00001, 0b00001, 0b11110}, // 5
    {0b01110, 0b10000, 0b10000, 0b11110, 0b10001, 0b10001, 0b01110}, // 6
    {0b11111, 0b00001, 0b00010, 0b00100, 0b01000, 0b01000, 0b01000}, // 7
    {0b01110, 0b10001, 0b10001, 0b01110, 0b10001, 0b10001, 0b01110}, // 8
    {0b01110, 0b10001, 0b10001, 0b01111, 0b00001, 0b00001, 0b01110}, // 9
};
const uint8_t DASH[GLYPH_H] = {0, 0, 0, 0b11111, 0, 0, 0};

int s_lastHour = -1;
int s_lastMinute = -1;
int s_lastYday = -1;
bool s_lastTimeValid = false;
bool s_lastWifi = false;
bool s_lastFresh = false;
int s_lastCount = -1;
int s_lastCpu[2] = {-2, -2};
int s_lastMem[2] = {-2, -2};
int s_lastDisk[2] = {-2, -2};
int s_lastTemp[2] = {-2, -2};
uint32_t s_lastSnapshotStamp = 0;
int s_lastAgeBucket = -1;
int s_lastHostStatus[2] = {-1, -1};
char s_lastName[2][24] = {{0}, {0}};

void drawGlyph(int x, int y, const uint8_t rows[GLYPH_H], uint16_t color) {
    for (int row = 0; row < GLYPH_H; ++row) {
        const uint8_t bits = rows[row];
        for (int col = 0; col < GLYPH_W; ++col) {
            if (bits & (1 << (GLYPH_W - 1 - col))) {
                tft.fillRect(x + col * SCALE, y + row * SCALE, SCALE, SCALE, color);
            }
        }
    }
}

void paintDigit(int slot, int digit, uint16_t color) {
    if (slot < 0 || slot >= 4) return;
    const int x = DIGIT_X[slot];
    tft.fillRect(x, CLOCK_Y, CELL_W, CELL_H, Theme::BG);
    if (digit >= 0 && digit <= 9) {
        drawGlyph(x + GLYPH_X_INSET, CLOCK_Y + GLYPH_Y_INSET,
                  DIGITS[digit], color);
    } else {
        drawGlyph(x + GLYPH_X_INSET, CLOCK_Y + GLYPH_Y_INSET,
                  DASH, Theme::INK_DIM);
    }
}

void paintColon() {
    for (int i = 0; i < 2; ++i) {
        tft.fillRect(COLON_X, COLON_DOT_Y[i], COLON_DOT, COLON_DOT, Theme::AMBER);
    }
}

void paintTime(int hour, int minute, bool valid) {
    const int digits[4] = {
        valid ? hour / 10 : -1,
        valid ? hour % 10 : -1,
        valid ? minute / 10 : -1,
        valid ? minute % 10 : -1
    };
    for (int i = 0; i < 4; ++i) {
        const uint16_t color = i < 2 ? Theme::INK : Theme::AMBER;
        paintDigit(i, digits[i], color);
    }
    paintColon();
}

void formatDate(char* out, size_t size, const struct tm& tmv, bool valid) {
    if (valid) {
        strftime(out, size, "%Y-%m-%d %a", &tmv);
    } else {
        snprintf(out, size, "NTP SYNCING");
    }
}

void paintDate(bool valid, const struct tm& tmv) {
    char date[24];
    formatDate(date, sizeof(date), tmv, valid);
    tft.fillRect(0, 6, SCREEN_W, 14, Theme::BG);
    Display::useFont("DMMono-11");
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(Theme::INK_DIM, Theme::BG);
    tft.drawString(date, 10, 7);
}

void paintLinkStatus(bool wifiConnected, bool fresh) {
    const char* label = !wifiConnected ? "OFFLINE" : (fresh ? "LIVE" : "STALE");
    const uint16_t dotColor = !wifiConnected ? Theme::CORAL : (fresh ? Theme::MINT : Theme::AMBER);
    tft.fillRect(SCREEN_W - 86, 5, 80, 16, Theme::BG);
    tft.fillCircle(SCREEN_W - 76, 12, 3, dotColor);
    Display::useFont("Silkscreen-12");
    tft.setTextDatum(TR_DATUM);
    tft.setTextColor(dotColor, Theme::BG);
    tft.drawString(label, SCREEN_W - 10, 6);
}

uint16_t metricColor(int value, bool temperature = false) {
    if (value < 0) return Theme::MUTED;
    if (temperature) {
        if (value >= 70) return Theme::CORAL;
        if (value >= 60) return Theme::AMBER;
        return Theme::MINT;
    }
    if (value >= 85) return Theme::CORAL;
    if (value >= 65) return Theme::AMBER;
    return Theme::MINT;
}

bool hostUp(const BeszelHost& host) {
    return strcasecmp(host.status, "up") == 0;
}

void paintHostHeader(int y, const BeszelHost* host, int ordinal) {
    tft.fillRect(0, y, SCREEN_W, 16, Theme::BG);
    Display::useFont("Silkscreen-12");
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(host ? Theme::SKY : Theme::MUTED, Theme::BG);
    char label[28];
    if (host && host->name[0]) {
        snprintf(label, sizeof(label), "%d %.14s", ordinal, host->name);
        tft.drawString(label, 10, y);
        const bool up = hostUp(*host);
        const uint16_t color = up ? Theme::MINT : Theme::CORAL;
        tft.fillCircle(SCREEN_W - 34, y + 7, 3, color);
        tft.setTextDatum(TR_DATUM);
        tft.setTextColor(color, Theme::BG);
        tft.drawString(up ? "UP" : "DOWN", SCREEN_W - 10, y);
    } else {
        snprintf(label, sizeof(label), "%d WAITING", ordinal);
        tft.drawString(label, 10, y);
    }
}

void printMetric(char* dst, size_t size, const char* key, int value, char suffix) {
    if (value < 0) snprintf(dst, size, "%s --", key);
    else snprintf(dst, size, "%s %d%c", key, value, suffix);
}

void paintHostValues(int y, const BeszelHost* host, bool showTemp) {
    tft.fillRect(0, y, SCREEN_W, 28, Theme::BG);
    if (!host) {
        Display::useFont("DMMono-11");
        tft.setTextDatum(TL_DATUM);
        tft.setTextColor(Theme::MUTED, Theme::BG);
        tft.drawString("CPU --   MEM --   DSK --", 10, y);
        return;
    }

    char left[18], right[18];
    printMetric(left, sizeof(left), "CPU", host->cpu, '%');
    printMetric(right, sizeof(right), "MEM", host->mem, '%');
    Display::useFont("DMMono-11");
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(metricColor(host->cpu), Theme::BG);
    tft.drawString(left, 10, y);
    tft.setTextColor(metricColor(host->mem), Theme::BG);
    tft.drawString(right, 125, y);

    printMetric(left, sizeof(left), "DSK", host->disk, '%');
    printMetric(right, sizeof(right), "TMP", showTemp ? host->temp : -1, 'C');
    tft.setTextColor(metricColor(host->disk), Theme::BG);
    tft.drawString(left, 10, y + 14);
    tft.setTextColor(metricColor(host->temp, true), Theme::BG);
    tft.drawString(right, 125, y + 14);
}

void paintData(const Settings& settings, const BeszelSnapshot& snapshot,
               bool wifiConnected, uint32_t nowMs) {
    tft.fillRect(0, 84, SCREEN_W, 156, Theme::BG);
    Display::dotsDivider(10, 84, SCREEN_W - 20);

    const BeszelHost* h0 = snapshot.count > 0 ? &snapshot.hosts[0] : nullptr;
    const BeszelHost* h1 = snapshot.count > 1 ? &snapshot.hosts[1] : nullptr;
    paintHostHeader(92, h0, 1);
    paintHostValues(110, h0, settings.showTemperature);
    Display::dotsDivider(10, 141, SCREEN_W - 20);
    paintHostHeader(150, h1, 2);
    paintHostValues(168, h1, settings.showTemperature);

    Display::dotsDivider(10, 201, SCREEN_W - 20);
    tft.fillRect(0, 208, SCREEN_W, 24, Theme::BG);
    Display::useFont("DMMono-11");
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(Theme::MUTED, Theme::BG);

    char left[28];
    const bool fresh = snapshot.valid && snapshot.fresh && wifiConnected;
    snprintf(left, sizeof(left), "BESZEL %s", fresh ? "SYNC" : "HOLD");
    tft.drawString(left, 10, 211);

    char right[28];
    if (snapshot.valid) {
        const uint32_t age = (nowMs - snapshot.fetchedAtMs) / 1000UL;
        snprintf(right, sizeof(right), "AGE %lus", (unsigned long)age);
    } else {
        snprintf(right, sizeof(right), "%.20s", snapshot.error[0] ? snapshot.error : "NO DATA");
    }
    tft.setTextDatum(TR_DATUM);
    tft.drawString(right, SCREEN_W - 10, 211);
}

void seedCache(const BeszelSnapshot& snapshot, bool wifiConnected) {
    s_lastSnapshotStamp = snapshot.fetchedAtMs;
    s_lastFresh = snapshot.fresh;
    s_lastWifi = wifiConnected;
    s_lastCount = snapshot.count;
    for (int i = 0; i < 2; ++i) {
        const bool present = i < snapshot.count;
        s_lastCpu[i] = present ? snapshot.hosts[i].cpu : -2;
        s_lastMem[i] = present ? snapshot.hosts[i].mem : -2;
        s_lastDisk[i] = present ? snapshot.hosts[i].disk : -2;
        s_lastTemp[i] = present ? snapshot.hosts[i].temp : -2;
        s_lastHostStatus[i] = present ? (hostUp(snapshot.hosts[i]) ? 1 : 0) : -1;
        snprintf(s_lastName[i], sizeof(s_lastName[i]), "%s",
                 present ? snapshot.hosts[i].name : "");
    }
    s_lastAgeBucket = -1;
}
} // namespace

void Screen::invalidateData() {
    s_lastSnapshotStamp = 0;
    s_lastCount = -1;
    s_lastFresh = false;
}

void Screen::draw(const Settings& settings, const BeszelSnapshot& snapshot,
                  uint32_t nowMs, bool wifiConnected) {
    Display::clear();

    const time_t now = time(nullptr);
    const bool timeValid = now > 1000000000L;
    struct tm tmv{};
    if (timeValid) localtime_r(&now, &tmv);

    paintDate(timeValid, tmv);
    paintLinkStatus(wifiConnected, snapshot.valid && snapshot.fresh && wifiConnected);
    paintTime(timeValid ? tmv.tm_hour : 0, timeValid ? tmv.tm_min : 0, timeValid);
    paintData(settings, snapshot, wifiConnected, nowMs);

    s_lastHour = timeValid ? tmv.tm_hour : -1;
    s_lastMinute = timeValid ? tmv.tm_min : -1;
    s_lastYday = timeValid ? tmv.tm_yday : -1;
    s_lastTimeValid = timeValid;
    seedCache(snapshot, wifiConnected);
}

void Screen::tick(const Settings& settings, const BeszelSnapshot& snapshot,
                  uint32_t nowMs, bool wifiConnected) {
    const time_t now = time(nullptr);
    const bool timeValid = now > 1000000000L;
    struct tm tmv{};
    if (timeValid) localtime_r(&now, &tmv);

    if (timeValid != s_lastTimeValid) {
        paintDate(timeValid, tmv);
        paintTime(timeValid ? tmv.tm_hour : 0, timeValid ? tmv.tm_min : 0, timeValid);
        s_lastTimeValid = timeValid;
        s_lastHour = timeValid ? tmv.tm_hour : -1;
        s_lastMinute = timeValid ? tmv.tm_min : -1;
        s_lastYday = timeValid ? tmv.tm_yday : -1;
    } else if (timeValid) {
        if (tmv.tm_hour != s_lastHour || tmv.tm_min != s_lastMinute) {
            const int next[4] = {tmv.tm_hour / 10, tmv.tm_hour % 10,
                                 tmv.tm_min / 10, tmv.tm_min % 10};
            const int prev[4] = {s_lastHour < 0 ? -1 : s_lastHour / 10,
                                 s_lastHour < 0 ? -1 : s_lastHour % 10,
                                 s_lastMinute < 0 ? -1 : s_lastMinute / 10,
                                 s_lastMinute < 0 ? -1 : s_lastMinute % 10};
            for (int i = 0; i < 4; ++i) {
                if (next[i] != prev[i]) {
                    paintDigit(i, next[i], i < 2 ? Theme::INK : Theme::AMBER);
                }
            }
            s_lastHour = tmv.tm_hour;
            s_lastMinute = tmv.tm_min;
        }
        if (tmv.tm_yday != s_lastYday) {
            paintDate(true, tmv);
            s_lastYday = tmv.tm_yday;
        }
    }

    bool repaintData = snapshot.fetchedAtMs != s_lastSnapshotStamp
                    || snapshot.fresh != s_lastFresh
                    || snapshot.count != s_lastCount
                    || wifiConnected != s_lastWifi;

    if (!repaintData) {
        for (int i = 0; i < snapshot.count && i < 2; ++i) {
            if (snapshot.hosts[i].cpu != s_lastCpu[i]
             || snapshot.hosts[i].mem != s_lastMem[i]
             || snapshot.hosts[i].disk != s_lastDisk[i]
             || snapshot.hosts[i].temp != s_lastTemp[i]
             || (hostUp(snapshot.hosts[i]) ? 1 : 0) != s_lastHostStatus[i]
             || strcmp(snapshot.hosts[i].name, s_lastName[i]) != 0) {
                repaintData = true;
                break;
            }
        }
    }

    if (repaintData) {
        paintLinkStatus(wifiConnected, snapshot.valid && snapshot.fresh && wifiConnected);
        paintData(settings, snapshot, wifiConnected, nowMs);
        seedCache(snapshot, wifiConnected);
    } else {
        const int ageBucket = snapshot.valid ? (int)((nowMs - snapshot.fetchedAtMs) / 1000UL) / 10 : -1;
        if (ageBucket != s_lastAgeBucket) {
            s_lastAgeBucket = ageBucket;
            tft.fillRect(118, 208, SCREEN_W - 128, 14, Theme::BG);
            Display::useFont("DMMono-11");
            tft.setTextDatum(TR_DATUM);
            tft.setTextColor(Theme::MUTED, Theme::BG);
            char right[24];
            if (snapshot.valid) {
                const uint32_t age = (nowMs - snapshot.fetchedAtMs) / 1000UL;
                snprintf(right, sizeof(right), "AGE %lus", (unsigned long)age);
            } else {
                snprintf(right, sizeof(right), "%.20s", snapshot.error[0] ? snapshot.error : "NO DATA");
            }
            tft.drawString(right, SCREEN_W - 10, 211);
        }
    }
}
