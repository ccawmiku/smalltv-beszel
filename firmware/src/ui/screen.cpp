#include "screen.h"
#include "config.h"
#include "display.h"
#include "theme.h"
#include <LittleFS.h>
#include <time.h>
#include <math.h>
#include <string.h>

namespace {
constexpr int TIME_X = 4;
constexpr int TIME_Y = 4;
constexpr int TIME_W = 232;
constexpr int TIME_H = 68;
constexpr int GROUP_X = 70;
constexpr int GROUP_W = 160;
constexpr int GROUP_H = 22;
constexpr int DEV_Y = 76;
constexpr int LOAD_Y = 104;
constexpr int RAM_Y = 132;
constexpr int ICMP_Y = 165;
constexpr int TCP_Y = 196;
constexpr uint8_t MAX_SQUARE = 19;

int s_lastHour = -1;
int s_lastMinute = -1;
bool s_lastTimeValid = false;
uint32_t s_lastSnapshotStamp = 0;
bool s_lastFresh = false;
bool s_lastWifi = false;
uint8_t s_lastDeviceCount = 255;
uint8_t s_lastIcmpCount = 255;
uint8_t s_lastTcpCount = 255;

uint16_t levelColor(uint8_t level) {
    switch (level) {
        case 0: return Theme::MINT;
        case 1: return Theme::AMBER;
        case 2: return Theme::CORAL;
        default: return Theme::MUTED;
    }
}

uint16_t deviceStatusColor(uint8_t level) {
    if (level == 0) return Theme::MINT;
    if (level == 1) return Theme::AMBER;
    return Theme::MUTED;
}

uint16_t lossColor(int16_t loss) {
    if (loss < 0) return Theme::MUTED;
    if (loss > 2) return Theme::CORAL;
    if (loss > 0) return Theme::AMBER;
    return Theme::MINT;
}

uint16_t latencyColor(int16_t ms) {
    if (ms < 0) return Theme::MUTED;
    if (ms > 150) return Theme::CORAL;
    if (ms > 80) return Theme::AMBER;
    return Theme::MINT;
}

struct GridMetrics {
    uint8_t rows;
    uint8_t cols;
    uint8_t size;
};

GridMetrics sharedGrid(uint8_t densest) {
    GridMetrics best{1, 1, 1};
    int bestScore = -1000;
    const int maxRows = min<int>(densest, GROUP_H);
    for (int rows = 1; rows <= maxRows; ++rows) {
        const int cols = (densest + rows - 1) / rows;
        const int size = min<int>(MAX_SQUARE,
                         min<int>((GROUP_H - (rows - 1)) / rows,
                                  (GROUP_W - (cols - 1)) / cols));
        if (size < 1) continue;
        const int score = size * 100 - rows;
        if (score > bestScore) {
            bestScore = score;
            best.rows = rows;
            best.cols = cols;
            best.size = size;
        }
    }
    return best;
}

GridMetrics gridForCount(uint8_t count, uint8_t size) {
    if (count == 0) return {1, 1, size};
    const int maxRows = max<int>(1, min<int>(count, GROUP_H / max<int>(1, size)));
    for (int rows = 1; rows <= maxRows; ++rows) {
        const int cols = (count + rows - 1) / rows;
        const int width = cols * size + (cols - 1);
        const int height = rows * size + (rows - 1);
        if (width <= GROUP_W && height <= GROUP_H) return {(uint8_t)rows, (uint8_t)cols, size};
    }
    return {1, 1, size};
}


const uint8_t FALLBACK_DIGITS[10][7] = {
    {0b01110, 0b10001, 0b10011, 0b10101, 0b11001, 0b10001, 0b01110},
    {0b00100, 0b01100, 0b00100, 0b00100, 0b00100, 0b00100, 0b01110},
    {0b01110, 0b10001, 0b00001, 0b00010, 0b00100, 0b01000, 0b11111},
    {0b11110, 0b00001, 0b00001, 0b01110, 0b00001, 0b00001, 0b11110},
    {0b00010, 0b00110, 0b01010, 0b10010, 0b11111, 0b00010, 0b00010},
    {0b11111, 0b10000, 0b10000, 0b11110, 0b00001, 0b00001, 0b11110},
    {0b01110, 0b10000, 0b10000, 0b11110, 0b10001, 0b10001, 0b01110},
    {0b11111, 0b00001, 0b00010, 0b00100, 0b01000, 0b01000, 0b01000},
    {0b01110, 0b10001, 0b10001, 0b01110, 0b10001, 0b10001, 0b01110},
    {0b01110, 0b10001, 0b10001, 0b01111, 0b00001, 0b00001, 0b01110}
};

void drawFallbackDigit(int digit, int x, int y, uint16_t color) {
    if (digit < 0 || digit > 9) return;
    for (int row = 0; row < 7; ++row) {
        for (int col = 0; col < 5; ++col) {
            if (FALLBACK_DIGITS[digit][row] & (1 << (4 - col))) {
                tft.fillRect(x + col * 7, y + row * 7, 7, 7, color);
            }
        }
    }
}

void paintFallbackClock(int hour, int minute) {
    const int digits[4] = {hour / 10, hour % 10, minute / 10, minute % 10};
    const int xs[4] = {31, 76, 129, 174};
    for (int i = 0; i < 4; ++i) {
        drawFallbackDigit(digits[i], xs[i], 16, i < 2 ? Theme::INK : Theme::AMBER);
    }
    tft.fillRect(114, 29, 7, 7, Theme::CORAL);
    tft.fillRect(114, 50, 7, 7, Theme::CORAL);
}

void paintClock(bool valid, int hour, int minute) {
    tft.fillRect(TIME_X, TIME_Y, TIME_W, TIME_H, Theme::BG);
    const bool hasVtFont = LittleFS.exists("/fonts/VT323-86.vlw");
    if (hasVtFont) {
        Display::useFont("VT323-86");
        tft.setTextDatum(TL_DATUM);
    } else if (valid) {
        // Migration fallback: firmware can be flashed before the new LittleFS.
        paintFallbackClock(hour, minute);
        return;
    } else {
        return;
    }

    if (!valid) {
        const char* text = "--:--";
        const int width = tft.textWidth(text);
        tft.setTextColor(Theme::INK_DIM, Theme::BG);
        tft.drawString(text, (SCREEN_W - width) / 2, 2);
        return;
    }

    char hh[3], mm[3];
    snprintf(hh, sizeof(hh), "%02d", hour);
    snprintf(mm, sizeof(mm), "%02d", minute);
    const int hw = tft.textWidth(hh);
    const int cw = tft.textWidth(":");
    const int mw = tft.textWidth(mm);
    int x = (SCREEN_W - (hw + cw + mw)) / 2;
    const int y = 2;

    tft.setTextColor(Theme::INK, Theme::BG);
    tft.drawString(hh, x, y);
    x += hw;
    tft.setTextColor(Theme::CORAL, Theme::BG);
    tft.drawString(":", x, y);
    x += cw;
    tft.setTextColor(Theme::AMBER, Theme::BG);
    tft.drawString(mm, x, y);
}

void paintLabel(const char* text, int y, uint16_t color) {
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(color, Theme::BG);
    tft.drawString(text, 10, y);
}

void paintLabelsAndRules() {
    Display::useFont("Silkscreen-12");
    paintLabel("DEV", 80, Theme::INK);
    paintLabel("LOAD", 108, Theme::INK_DIM);
    paintLabel("RAM", 136, Theme::INK_DIM);
    paintLabel("ICMP", 169, Theme::SKY);
    paintLabel("TCP", 200, Theme::SKY);

    for (int x = 10; x < 230; x += 5) {
        tft.drawPixel(x, 72, Theme::LINE);
        tft.drawPixel(x, 158, Theme::LINE);
    }
}

void drawOneSquare(int x, int y, int size, uint16_t color) {
    tft.fillRect(x, y, size, size, color);
}

void drawSplitSquare(int x, int y, int size, uint16_t topColor, uint16_t bottomColor) {
    if (size < 3) {
        drawOneSquare(x, y, size, topColor == Theme::MUTED ? bottomColor : topColor);
        return;
    }
    const int topHeight = (size - 1) / 2;
    const int bottomHeight = size - topHeight - 1;
    tft.fillRect(x, y, size, topHeight, topColor);
    tft.fillRect(x, y + topHeight, size, 1, Theme::BG);
    tft.fillRect(x, y + topHeight + 1, size, bottomHeight, bottomColor);
}

void clearGroup(int y) {
    tft.fillRect(GROUP_X, y, GROUP_W, GROUP_H, Theme::BG);
}

template <typename Paint>
void drawDistributed(uint8_t count, int y, uint8_t size, Paint paintAt) {
    clearGroup(y);
    if (!count || !size) return;
    const GridMetrics grid = gridForCount(count, size);
    const int rows = grid.rows;
    const int rowHeight = rows * size + (rows - 1);
    const int top = y + (GROUP_H - rowHeight) / 2;
    int remaining = count;

    for (int row = 0; row < rows; ++row) {
        const int rowsLeft = rows - row;
        const int inRow = (remaining + rowsLeft - 1) / rowsLeft;
        int yy = top;
        if (rows > 1) yy = top + (int)lroundf((float)row * (rowHeight - size) / (rows - 1));
        for (int col = 0; col < inRow; ++col) {
            int xx = GROUP_X;
            if (inRow > 1) {
                xx = GROUP_X + (int)lroundf((float)col * (GROUP_W - size) / (inRow - 1));
            } else {
                xx = GROUP_X + (GROUP_W - size) / 2;
            }
            paintAt(xx, yy, size, remaining - 1);
            remaining--;
        }
    }
}

void paintDeviceGroups(const BeszelSnapshot& snapshot) {
    const uint8_t densest = max<uint8_t>(snapshot.deviceCount,
                              max<uint8_t>(snapshot.icmpCount, snapshot.tcpCount));
    const uint8_t size = sharedGrid(densest).size;

    drawDistributed(snapshot.deviceCount, DEV_Y, size,
        [&](int x, int y, int s, int index) {
            const uint8_t level = snapshot.devices[index].status;
            drawOneSquare(x, y, s, deviceStatusColor(level));
        });

    drawDistributed(snapshot.deviceCount, LOAD_Y, size,
        [&](int x, int y, int s, int index) {
            drawOneSquare(x, y, s, levelColor(snapshot.devices[index].load));
        });

    drawDistributed(snapshot.deviceCount, RAM_Y, size,
        [&](int x, int y, int s, int index) {
            drawOneSquare(x, y, s, levelColor(snapshot.devices[index].ram));
        });

    drawDistributed(snapshot.icmpCount, ICMP_Y, size,
        [&](int x, int y, int s, int index) {
            const BeszelNetworkPoint& p = snapshot.icmp[index];
            drawSplitSquare(x, y, s, lossColor(p.loss), latencyColor(p.latency));
        });

    drawDistributed(snapshot.tcpCount, TCP_Y, size,
        [&](int x, int y, int s, int index) {
            const BeszelNetworkPoint& p = snapshot.tcp[index];
            drawSplitSquare(x, y, s, lossColor(p.loss), latencyColor(p.latency));
        });
}

void paintFooter(bool fresh, bool wifiConnected) {
    tft.fillRect(10, 230, 220, 2, Theme::BG);
    const uint16_t color = !wifiConnected ? Theme::MUTED
                         : fresh ? Theme::MINT : Theme::AMBER;
    tft.fillRect(10, 230, 220, 2, color);
}

void seedCache(const BeszelSnapshot& snapshot, bool wifiConnected) {
    s_lastSnapshotStamp = snapshot.fetchedAtMs;
    s_lastFresh = snapshot.fresh;
    s_lastWifi = wifiConnected;
    s_lastDeviceCount = snapshot.deviceCount;
    s_lastIcmpCount = snapshot.icmpCount;
    s_lastTcpCount = snapshot.tcpCount;
}
} // namespace

void Screen::invalidateData() {
    s_lastSnapshotStamp = 0;
    s_lastFresh = false;
    s_lastDeviceCount = 255;
    s_lastIcmpCount = 255;
    s_lastTcpCount = 255;
}

void Screen::draw(const Settings&, const BeszelSnapshot& snapshot,
                  uint32_t, bool wifiConnected) {
    Display::clear();
    const time_t now = time(nullptr);
    const bool timeValid = now > 1000000000L;
    struct tm tmv{};
    if (timeValid) localtime_r(&now, &tmv);

    paintClock(timeValid, timeValid ? tmv.tm_hour : 0, timeValid ? tmv.tm_min : 0);
    paintLabelsAndRules();
    paintDeviceGroups(snapshot);
    paintFooter(snapshot.valid && snapshot.fresh && wifiConnected, wifiConnected);

    s_lastHour = timeValid ? tmv.tm_hour : -1;
    s_lastMinute = timeValid ? tmv.tm_min : -1;
    s_lastTimeValid = timeValid;
    seedCache(snapshot, wifiConnected);
}

void Screen::tick(const Settings&, const BeszelSnapshot& snapshot,
                  uint32_t, bool wifiConnected) {
    const time_t now = time(nullptr);
    const bool timeValid = now > 1000000000L;
    struct tm tmv{};
    if (timeValid) localtime_r(&now, &tmv);

    if (timeValid != s_lastTimeValid
        || (timeValid && (tmv.tm_hour != s_lastHour || tmv.tm_min != s_lastMinute))) {
        paintClock(timeValid, timeValid ? tmv.tm_hour : 0, timeValid ? tmv.tm_min : 0);
        s_lastTimeValid = timeValid;
        s_lastHour = timeValid ? tmv.tm_hour : -1;
        s_lastMinute = timeValid ? tmv.tm_min : -1;
    }

    const bool dataChanged = snapshot.fetchedAtMs != s_lastSnapshotStamp
                          || snapshot.fresh != s_lastFresh
                          || snapshot.deviceCount != s_lastDeviceCount
                          || snapshot.icmpCount != s_lastIcmpCount
                          || snapshot.tcpCount != s_lastTcpCount;
    if (dataChanged) {
        paintDeviceGroups(snapshot);
        paintFooter(snapshot.valid && snapshot.fresh && wifiConnected, wifiConnected);
        seedCache(snapshot, wifiConnected);
    } else if (wifiConnected != s_lastWifi) {
        paintFooter(snapshot.valid && snapshot.fresh && wifiConnected, wifiConnected);
        s_lastWifi = wifiConnected;
    }
}
