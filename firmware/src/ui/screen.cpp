#include "screen.h"
#include "config.h"
#include "display.h"
#include "lamps.h"
#include "local_clock.h"
#include "theme.h"
#include "character_asset.h"
#include "clock_glyphs.h"
#include "netwatch.h"
#include <sys/time.h>

namespace {
constexpr int HOURS_X = 4;
constexpr int MINUTES_X = 88;
constexpr int SECONDS_X = 164;
constexpr int SECONDS_Y = 44;
constexpr int CLOCK_TEXT_Y = 2;
constexpr int COLON_X = 76;
constexpr int DATE_X = 204;
constexpr int EDGE_X = 8;
constexpr int EDGE_W = 225;
constexpr int CLOCK_RULE_Y = 72;
constexpr int PROBE_RULE_Y = 178;
constexpr int VALUE_Y = 210;
constexpr int VALUE_H = 22;
// 左下角读数最多占到 116，右侧留给离线唤醒提示。
constexpr int VALUE_W = 116;
constexpr int WAKE_LEFT = 118;
constexpr int WAKE_RIGHT = 234;
constexpr int HIDDEN_DIGIT = -2;
uint8_t s_statusColors[] = {0, 1, 2, 3, 4};
char s_lastValue[28]{};
char s_lastWake[20]{};
uint16_t s_lastWakeColor = 0;

tm s_lastClock{};
bool s_lastTimeValid = false;
bool s_colonLit = false;
uint8_t s_lastDeviceCount = 0;
uint8_t s_lastProbeCount = 0;
DevicePreference s_lastPreferences[10]{};
uint8_t s_lastPreferenceCount = 0;
uint8_t s_cpuPainted[BESZEL_MAX_DEVICES];
uint8_t s_netPainted[BESZEL_MAX_DEVICES];
uint8_t s_loadPainted[BESZEL_MAX_DEVICES];
uint8_t s_ramPainted[BESZEL_MAX_DEVICES];
uint8_t s_probePainted[2 * BESZEL_MAX_NETWORK_ITEMS];
bool s_characterShown = false;
int8_t s_lastHighlightIndex = -1;
bool s_lastFresh = false;
bool s_lastWifi = false;

const uint8_t PIXEL_DIGITS[10][7] = {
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

// Draw horizontal runs of changed pixels, never blank a clock rectangle first.
void paintRowDiff(uint32_t before, uint32_t after, int x, int y, int scale,
                  uint16_t color, bool colorChanged = false) {
    uint32_t dirty = colorChanged ? before | after : before ^ after;
    while (dirty) {
        const int start = __builtin_ctz(dirty);
        const bool on = (after >> start) & 1U;
        int end = start;
        do {
            dirty &= ~(1UL << end++);
        } while (end < 32 && ((dirty >> end) & 1U) && ((after >> end) & 1U) == on);
        tft.fillRect(x + start * scale, y, (end - start) * scale, scale, on ? color : Theme::BG);
    }
}

uint32_t clockRow(int digit, int row, bool large) {
    if (digit == HIDDEN_DIGIT) return 0;
    if (large) return pgm_read_dword(&CLOCK_GLYPHS[digit < 0 ? 10 : digit][row]);
    if (digit < 0) return row == 3 ? 31 : 0;
    return PIXEL_DIGITS[digit][row];  // reverse the five bits below for the pixel font
}

void paintNumberDiff(int before, int after, int x, int y, int scale, uint16_t color,
                     bool large = false, bool colorChanged = false) {
    for (int divisor : {10, 1}) {
        const int oldDigit = before < 0 ? before : before / divisor % 10;
        const int newDigit = after < 0 ? after : after / divisor % 10;
        if (oldDigit != newDigit || colorChanged) {
            for (int row = 0; row < (large ? CLOCK_GLYPH_H : 7); ++row) {
                uint32_t oldMask = clockRow(oldDigit, row, large);
                uint32_t newMask = clockRow(newDigit, row, large);
                if (!large) {
                    auto reverse5 = [](uint32_t mask) {
                        return ((mask & 1) << 4) | ((mask & 2) << 2) | (mask & 4)
                            | ((mask & 8) >> 2) | ((mask & 16) >> 4);
                    };
                    oldMask = reverse5(oldMask);
                    newMask = reverse5(newMask);
                }
                paintRowDiff(oldMask, newMask, x, y + row * scale, scale, color, colorChanged);
            }
        }
        x += large ? CLOCK_ADVANCE : 6 * scale;
    }
}

void paintColon(bool lit) {
    const uint16_t color = lit ? Theme::CORAL : Theme::BG;
    tft.fillRect(COLON_X, 23, 7, 7, color);
    tft.fillRect(COLON_X, 43, 7, 7, color);
    s_colonLit = lit;
}

void paintClock(bool valid, const tm& local, bool first = false) {
    const tm& old = s_lastClock;
    const bool oldValid = !first && s_lastTimeValid;
    const int oldPlaceholder = first ? HIDDEN_DIGIT : -1;
    const bool recolor = oldValid != valid;
    paintNumberDiff(oldValid ? old.tm_hour : oldPlaceholder, valid ? local.tm_hour : -1,
                    HOURS_X, CLOCK_TEXT_Y, 1, valid ? Theme::INK : Theme::INK_DIM, true, recolor);
    paintNumberDiff(oldValid ? old.tm_min : oldPlaceholder, valid ? local.tm_min : -1,
                    MINUTES_X, CLOCK_TEXT_Y, 1, valid ? Theme::AMBER : Theme::INK_DIM, true, recolor);
    paintNumberDiff(oldValid ? old.tm_sec : oldPlaceholder, valid ? local.tm_sec : -1,
                    SECONDS_X, SECONDS_Y, 2, Theme::LILAC);
    paintNumberDiff(oldValid ? old.tm_mon + 1 : HIDDEN_DIGIT, valid ? local.tm_mon + 1 : HIDDEN_DIGIT,
                    DATE_X, 2, 3, Theme::INK);
    paintNumberDiff(oldValid ? old.tm_mday : HIDDEN_DIGIT, valid ? local.tm_mday : HIDDEN_DIGIT,
                    DATE_X, 32, 3, Theme::INK_DIM);
    if (recolor) tft.drawFastHLine(DATE_X, 27, 33, valid ? Theme::LINE : Theme::BG);
    const bool colonLit = valid && local.tm_sec % 2 == 0;
    if (first || colonLit != s_colonLit) paintColon(colonLit);
    s_lastClock = local;
    s_lastTimeValid = valid;
}

void paintLabel(const char* text, int y, uint16_t color) {
    tft.setTextDatum(ML_DATUM);
    tft.setTextColor(color, Theme::BG);
    tft.drawString(text, 10, y);
}

void paintLabelsAndRules() {
    for (int x = EDGE_X; x < EDGE_X + EDGE_W; x += 5) {
        tft.drawPixel(x, CLOCK_RULE_Y, Theme::LINE);
        tft.drawPixel(x, PROBE_RULE_Y, Theme::LINE);
    }
    Display::useFont("Silkscreen-12");
    paintLabel("CPU", Lamps::CpuY, Theme::INK);
    paintLabel("LOAD", Lamps::LoadY, Theme::AMBER);
    paintLabel("RAM", Lamps::RamY, Theme::LILAC);
    paintLabel("NET", Lamps::NetY, Theme::MINT);
    paintLabel("PING", Lamps::ProbeY, Theme::SKY);
}

void paintLamp(int index, int count, int center, uint8_t level) {
    const int x = Lamps::x(index, count);
    const int y = Lamps::y(center, count);
    const int size = Lamps::size(count);
    tft.fillRect(x, y, size, size, Theme::STATUS_COLORS[s_statusColors[level <= Lamps::Dim ? level : Lamps::Gray]]);
}

uint8_t animationBeat(const timeval& utc, bool timeValid, uint32_t nowMs) {
    const uint64_t clockMs = timeValid ? static_cast<uint64_t>(utc.tv_sec) * 1000 + utc.tv_usec / 1000 : nowMs;
    return Lamps::beat(clockMs);
}

void paintAnimated(const BeszelSnapshot& snapshot, uint8_t beat, bool force) {
    for (int i = 0; i < snapshot.deviceCount; ++i) {
        const BeszelDeviceSquare& device = snapshot.devices[i];
        const uint8_t cpu = Lamps::cpu(device.status, device.cpu, beat);
        if (force || cpu != s_cpuPainted[i]) {
            paintLamp(i, snapshot.deviceCount, Lamps::CpuY, cpu);
            s_cpuPainted[i] = cpu;
        }
        const uint8_t net = Lamps::network(device.status, device.netBPS, beat);
        if (force || net != s_netPainted[i]) {
            paintLamp(i, snapshot.deviceCount, Lamps::NetY, net);
            s_netPainted[i] = net;
        }
    }
}

// 只重画数值变化的 LOAD/RAM/PING 灯，避免整块清屏闪烁。
void paintChangedLamps(const BeszelSnapshot& snapshot, bool force) {
    for (int i = 0; i < snapshot.deviceCount; ++i) {
        const BeszelDeviceSquare& device = snapshot.devices[i];
        const bool online = device.status == Lamps::Green;
        const uint8_t load = online ? device.load : static_cast<uint8_t>(Lamps::Gray);
        if (force || load != s_loadPainted[i]) {
            paintLamp(i, snapshot.deviceCount, Lamps::LoadY, load);
            s_loadPainted[i] = load;
        }
        const uint8_t ram = online ? device.ram : static_cast<uint8_t>(Lamps::Gray);
        if (force || ram != s_ramPainted[i]) {
            paintLamp(i, snapshot.deviceCount, Lamps::RamY, ram);
            s_ramPainted[i] = ram;
        }
    }
    const int probeCount = snapshot.icmpCount + snapshot.tcpCount;
    for (int i = 0; i < probeCount; ++i) {
        const BeszelNetworkPoint& probe = i < snapshot.icmpCount
            ? snapshot.icmp[i] : snapshot.tcp[i - snapshot.icmpCount];
        if (force || probe.level != s_probePainted[i]) {
            paintLamp(i, probeCount, Lamps::probeY(i, probeCount), probe.level);
            s_probePainted[i] = probe.level;
        }
    }
}

const DevicePreference* preferenceFor(const Settings& settings, const char* id) {
    for (uint8_t i = 0; i < settings.devicePreferenceCount; ++i) {
        if (strcmp(settings.devicePreferences[i].id, id) == 0) return &settings.devicePreferences[i];
    }
    return nullptr;
}

void paintDeviceTags(const Settings& settings, const BeszelSnapshot& snapshot) {
    static constexpr uint16_t TAG_COLORS[] = {
        Theme::INK, Theme::AMBER, Theme::MINT, Theme::BLUE, Theme::LILAC
    };
    Display::useFont("Silkscreen-12");
    tft.setTextDatum(TC_DATUM);
    for (uint8_t i = 0; i < snapshot.deviceCount; ++i) {
        const BeszelDeviceSquare& device = snapshot.devices[i];
        const DevicePreference* pref = preferenceFor(settings, device.id);
        char label[7];
        if (pref && pref->label[0]) strlcpy(label, pref->label, sizeof(label));
        else snprintf(label, sizeof(label), "%02u", static_cast<unsigned>(i + 1));
        const uint8_t color = pref ? min<uint8_t>(pref->color, 4) : 0;
        const int centerX = Lamps::x(i, snapshot.deviceCount) + Lamps::size(snapshot.deviceCount) / 2;
        tft.setTextColor(TAG_COLORS[color], Theme::BG);
        tft.drawString(label, centerX, 77);
    }
    tft.setTextDatum(TL_DATUM);
}

int selectedIndicatorIndex(const Settings& settings, const BeszelSnapshot& snapshot, uint32_t nowMs) {
    const int count = static_cast<int>(snapshot.deviceCount) * 4;
    return count ? static_cast<int>((nowMs / (1000UL * settings.rotateSec)) % count) : -1;
}

void paintDeviceHighlight(const BeszelSnapshot& snapshot, int selected, int metric) {
    if (selected < 0 || selected >= snapshot.deviceCount || metric < 0 || metric > 3) return;
    const int centers[] = {Lamps::CpuY, Lamps::LoadY, Lamps::RamY, Lamps::NetY};
    const int size = Lamps::size(snapshot.deviceCount);
    const int x = Lamps::x(selected, snapshot.deviceCount);
    const int y = Lamps::y(centers[metric], snapshot.deviceCount);
    tft.drawRect(x - 2, y - 2, size + 4, size + 4, Theme::INK);
}

void eraseHighlight(const BeszelSnapshot& snapshot, int selected, int metric) {
    if (selected < 0 || selected >= snapshot.deviceCount || metric < 0 || metric > 3) return;
    const int centers[] = {Lamps::CpuY, Lamps::LoadY, Lamps::RamY, Lamps::NetY};
    const int size = Lamps::size(snapshot.deviceCount);
    const int x = Lamps::x(selected, snapshot.deviceCount);
    const int y = Lamps::y(centers[metric], snapshot.deviceCount);
    // 只擦除框线所在四条边，避免覆盖灯格本身
    tft.fillRect(x - 2, y - 2, size + 4, 1, Theme::BG);
    tft.fillRect(x - 2, y + size + 1, size + 4, 1, Theme::BG);
    tft.fillRect(x - 2, y - 2, 1, size + 4, Theme::BG);
    tft.fillRect(x + size + 1, y - 2, 1, size + 4, Theme::BG);
}

// 右下角离线唤醒提示：倒计时 / WOL 等待 / 失败。
void paintWakeLabel() {
    const char* text = Netwatch::label();
    if (!text) {
        if (s_lastWake[0]) {
            tft.fillRect(WAKE_LEFT, VALUE_Y, SCREEN_W - WAKE_LEFT, VALUE_H, Theme::BG);
            s_lastWake[0] = 0;
        }
        return;
    }
    const uint16_t color = Netwatch::color();
    if (strcmp(s_lastWake, text) == 0 && color == s_lastWakeColor) return;
    strlcpy(s_lastWake, text, sizeof(s_lastWake));
    s_lastWakeColor = color;
    tft.fillRect(WAKE_LEFT, VALUE_Y, SCREEN_W - WAKE_LEFT, VALUE_H, Theme::BG);
    Display::useFont("Silkscreen-12");
    tft.setTextDatum(MR_DATUM);
    tft.setTextColor(color, Theme::BG);
    tft.drawString(text, WAKE_RIGHT, VALUE_Y + VALUE_H / 2);
    tft.setTextDatum(TL_DATUM);
}

void paintSelectedValue(const BeszelSnapshot& snapshot, int selected, int metric) {
    if (selected < 0 || selected >= snapshot.deviceCount || metric < 0 || metric > 3) {
        if (s_lastValue[0]) tft.fillRect(6, VALUE_Y, VALUE_W - 6, VALUE_H, Theme::BG);
        s_lastValue[0] = 0;
        return;
    }
    const BeszelDeviceSquare& device = snapshot.devices[selected];
    char value[28];
    const char* label[] = {"CPU", "LOAD", "RAM", "NET"};
    if (metric == 0) {
        if (device.cpu < 0) snprintf(value, sizeof(value), "%s --", label[metric]);
        else snprintf(value, sizeof(value), "%s %d%%", label[metric], device.cpu);
    } else if (metric == 1) {
        if (device.loadPct < 0) snprintf(value, sizeof(value), "%s --", label[metric]);
        else snprintf(value, sizeof(value), "%s %d", label[metric], device.loadPct);
    } else if (metric == 2) {
        if (device.ramPct < 0) snprintf(value, sizeof(value), "%s --", label[metric]);
        else snprintf(value, sizeof(value), "%s %d%%", label[metric], device.ramPct);
    } else if (device.netBPS < 0) {
        snprintf(value, sizeof(value), "%s --", label[metric]);
    } else if (device.netBPS >= 1000000) {
        const int64_t tenths = (device.netBPS + 50000) / 100000;
        snprintf(value, sizeof(value), "NET %lld.%lldMB/s", static_cast<long long>(tenths / 10), static_cast<long long>(tenths % 10));
    } else if (device.netBPS >= 1000) {
        const int64_t tenths = (device.netBPS + 50) / 100;
        snprintf(value, sizeof(value), "NET %lld.%lldKB/s", static_cast<long long>(tenths / 10), static_cast<long long>(tenths % 10));
    } else {
        snprintf(value, sizeof(value), "NET %lldB/s", static_cast<long long>(device.netBPS));
    }
    if (strcmp(s_lastValue, value) == 0) return;
    strlcpy(s_lastValue, value, sizeof(s_lastValue));
    tft.fillRect(6, VALUE_Y, VALUE_W - 6, VALUE_H, Theme::BG);
    Display::useFont("Silkscreen-12");
    tft.setTextDatum(ML_DATUM);
    tft.setTextColor(Theme::INK, Theme::BG);
    tft.drawString(value, 8, VALUE_Y + VALUE_H / 2);
}

bool allDevicesSteadyGreen(const BeszelSnapshot& snapshot) {
    if (!snapshot.deviceCount) return false;
    for (uint8_t i = 0; i < snapshot.deviceCount; ++i) {
        const auto& device = snapshot.devices[i];
        if (device.status != Lamps::Green || device.load != Lamps::Green || device.ram != Lamps::Green
            || device.cpu < 0 || device.cpu > 15 || device.netBPS <= 0 || device.netBPS > Lamps::NetBlinkAboveBPS) return false;
    }
    for (uint8_t i = 0; i < snapshot.icmpCount; ++i) if (snapshot.icmp[i].level != Lamps::Green) return false;
    for (uint8_t i = 0; i < snapshot.tcpCount; ++i) if (snapshot.tcp[i].level != Lamps::Green) return false;
    return true;
}

void clearBelowClock() {
    for (int y = CLOCK_RULE_Y + 1; y < SCREEN_H; y += 40) {
        tft.fillRect(0, y, SCREEN_W, min(40, SCREEN_H - y), Theme::BG);
        yield();
    }
}

void paintCharacter() {
    clearBelowClock();
    s_lastWake[0] = 0;
    // The image is in flash; yield between independent SPI transfers.
    constexpr int CHUNK_ROWS = 8;
    const int x = (SCREEN_W - CHARACTER_W) / 2;
    tft.setSwapBytes(true);
    for (int row = 0; row < CHARACTER_H; row += CHUNK_ROWS) {
        const int rows = min(CHUNK_ROWS, CHARACTER_H - row);
        tft.pushImage(x, 78 + row, CHARACTER_W, rows, CHARACTER_RGB565 + row * CHARACTER_W);
        yield();
    }
    tft.setSwapBytes(false);
}

void paintDeviceGroups(const Settings& settings, const BeszelSnapshot& snapshot, uint8_t beat,
                       int highlight, bool showCharacter) {
    s_lastDeviceCount = snapshot.deviceCount;
    s_lastProbeCount = snapshot.icmpCount + snapshot.tcpCount;
    s_lastPreferenceCount = settings.devicePreferenceCount;
    memcpy(s_lastPreferences, settings.devicePreferences, sizeof(s_lastPreferences));
    s_lastHighlightIndex = -1;
    s_lastValue[0] = 0;
    if (showCharacter) {
        if (!s_characterShown) paintCharacter();
        s_characterShown = true;
        return;
    }
    if (s_characterShown) {
        clearBelowClock();
        paintLabelsAndRules();
        s_characterShown = false;
    } else {
        // Include both outside edges of the white outline when the grid moves.
        tft.fillRect(Lamps::BankLeft - 2, CLOCK_RULE_Y + 1, Lamps::BankWidth + 4,
                     PROBE_RULE_Y - CLOCK_RULE_Y - 1, Theme::BG);
        tft.fillRect(Lamps::BankLeft, PROBE_RULE_Y + 1, Lamps::BankWidth,
                     Lamps::FooterY - PROBE_RULE_Y - 1, Theme::BG);
        tft.fillRect(6, VALUE_Y, VALUE_W - 6, VALUE_H, Theme::BG);
    }
    paintDeviceTags(settings, snapshot);
    paintAnimated(snapshot, beat, true);
    paintChangedLamps(snapshot, true);
    if (highlight >= 0) {
        const int selected = highlight % snapshot.deviceCount;
        const int metric = highlight / snapshot.deviceCount;
        paintSelectedValue(snapshot, selected, metric);
        paintDeviceHighlight(snapshot, selected, metric);
    }
    s_lastHighlightIndex = highlight;
}

void paintFooter(bool fresh, bool wifiConnected) {
    s_lastFresh = fresh;
    s_lastWifi = wifiConnected;
}
} // namespace

void Screen::draw(const Settings& settings, const BeszelSnapshot& snapshot,
                  uint32_t nowMs, bool wifiConnected) {
    Display::clear();
    s_characterShown = false;
    memcpy(s_statusColors, settings.statusColors, sizeof(s_statusColors));
    paintLabelsAndRules();
    timeval utc{};
    tm local{};
    gettimeofday(&utc, nullptr);
    const bool valid = LocalClock::read(utc.tv_sec, settings.tzMinutes, local);
    paintClock(valid, local, true);
    paintDeviceGroups(settings, snapshot, animationBeat(utc, valid, nowMs),
                      selectedIndicatorIndex(settings, snapshot, nowMs), allDevicesSteadyGreen(snapshot));
    s_lastWake[0] = 0;
    paintWakeLabel();
    paintFooter(snapshot.valid && snapshot.fresh && wifiConnected, wifiConnected);
}

void Screen::tick(const Settings& settings, const BeszelSnapshot& snapshot,
                  uint32_t nowMs, bool wifiConnected) {
    tm local{};
    timeval utc{};
    gettimeofday(&utc, nullptr);
    const bool valid = LocalClock::read(utc.tv_sec, settings.tzMinutes, local);
    if (valid != s_lastTimeValid || local.tm_hour != s_lastClock.tm_hour
        || local.tm_min != s_lastClock.tm_min || local.tm_sec != s_lastClock.tm_sec
        || local.tm_mon != s_lastClock.tm_mon || local.tm_mday != s_lastClock.tm_mday) {
        paintClock(valid, local);
    }

    const bool preferencesChanged = settings.devicePreferenceCount != s_lastPreferenceCount
        || memcmp(settings.devicePreferences, s_lastPreferences, sizeof(s_lastPreferences)) != 0;
    const bool colorsChanged = memcmp(s_statusColors, settings.statusColors, sizeof(s_statusColors)) != 0;
    if (colorsChanged) memcpy(s_statusColors, settings.statusColors, sizeof(s_statusColors));
    const int highlight = selectedIndicatorIndex(settings, snapshot, nowMs);
    const uint8_t beat = animationBeat(utc, valid, nowMs);
    const bool showCharacter = allDevicesSteadyGreen(snapshot);
    const bool structuralChange = snapshot.deviceCount != s_lastDeviceCount
        || snapshot.icmpCount + snapshot.tcpCount != s_lastProbeCount || preferencesChanged;
    if (structuralChange || showCharacter != s_characterShown) {
        paintDeviceGroups(settings, snapshot, beat, highlight, showCharacter);
    } else if (!showCharacter) {
        paintAnimated(snapshot, beat, colorsChanged);
        paintChangedLamps(snapshot, colorsChanged);
        if (highlight != s_lastHighlightIndex && s_lastHighlightIndex >= 0) {
            eraseHighlight(snapshot, s_lastHighlightIndex % snapshot.deviceCount,
                           s_lastHighlightIndex / snapshot.deviceCount);
        }
        if (highlight >= 0) {
            const int selected = highlight % snapshot.deviceCount;
            const int metric = highlight / snapshot.deviceCount;
            paintSelectedValue(snapshot, selected, metric);
            if (highlight != s_lastHighlightIndex) paintDeviceHighlight(snapshot, selected, metric);
        }
        s_lastHighlightIndex = highlight;
    }

    paintWakeLabel();

    const bool fresh = snapshot.valid && snapshot.fresh && wifiConnected;
    if (fresh != s_lastFresh || wifiConnected != s_lastWifi) paintFooter(fresh, wifiConnected);
}
