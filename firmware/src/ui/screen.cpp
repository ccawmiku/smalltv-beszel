#include "screen.h"
#include "config.h"
#include "display.h"
#include "lamps.h"
#include "local_clock.h"
#include "theme.h"
#include "character_asset.h"
#include <LittleFS.h>
#include <sys/time.h>

namespace {
constexpr int TIME_X = 0;
constexpr int TIME_Y = 2;
constexpr int TIME_W = 240;
constexpr int TIME_H = 67;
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
constexpr int HISTORY_X = 120;
constexpr int HISTORY_Y = 210;
constexpr int HISTORY_W = 110;
constexpr int HISTORY_H = 22;
constexpr uint32_t HISTORY_SAMPLE_MS = 5UL * 60 * 1000;
constexpr int HISTORY_POINTS = 288;

// Beszel green, yellow, red and muted LEDs, converted to RGB565.
constexpr uint16_t LED_COLORS[] = {0x262B, 0xED81, 0xEA28, 0x6B8F, 0x0923};

tm s_lastClock{};
bool s_lastTimeValid = false;
bool s_colonLit = false;
uint32_t s_lastSnapshotStamp = 0;
uint8_t s_lastDeviceCount = 0;
uint8_t s_lastProbeCount = 0;
DevicePreference s_lastPreferences[10]{};
uint8_t s_lastPreferenceCount = 0;
uint8_t s_cpuPainted[BESZEL_MAX_DEVICES];
uint8_t s_netPainted[BESZEL_MAX_DEVICES];
uint8_t s_loadPainted[BESZEL_MAX_DEVICES];
uint8_t s_ramPainted[BESZEL_MAX_DEVICES];
uint8_t s_probePainted[BESZEL_MAX_NETWORK_ITEMS];
uint8_t s_history[BESZEL_MAX_DEVICES][HISTORY_POINTS];
uint16_t s_historySamples = 0;
uint16_t s_historyCursor = 0;
uint32_t s_lastHistorySampleMs = 0;
bool s_historyInitialized = false;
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

void paintNumber(int value, int x, int y, int scale, uint16_t color) {
    const int digits[] = {value < 0 ? -1 : value / 10, value < 0 ? -1 : value % 10};
    for (int digit : digits) {
        for (int row = 0; row < 7; ++row) {
            const uint8_t bits = digit < 0 ? (row == 3 ? 0b11111 : 0) : PIXEL_DIGITS[digit][row];
            for (int col = 0; col < 5; ++col) {
                if (bits & (1 << (4 - col))) {
                    tft.fillRect(x + col * scale, y + row * scale, scale, scale, color);
                }
            }
        }
        x += 6 * scale;
    }
}

void paintSeconds(int second) {
    tft.fillRect(SECONDS_X, SECONDS_Y, 24, 16, Theme::BG);
    paintNumber(second, SECONDS_X, SECONDS_Y, 2, Theme::LILAC);
}

void paintColon(bool lit) {
    const uint16_t color = lit ? Theme::CORAL : Theme::BG;
    tft.fillRect(COLON_X, 23, 7, 7, color);
    tft.fillRect(COLON_X, 43, 7, 7, color);
    s_colonLit = lit;
}

void paintClock(bool valid, const tm& local) {
    tft.fillRect(TIME_X, TIME_Y, TIME_W, TIME_H, Theme::BG);
    const uint16_t hourColor = valid ? Theme::INK : Theme::INK_DIM;
    const uint16_t minuteColor = valid ? Theme::AMBER : Theme::INK_DIM;
    if (LittleFS.exists("/fonts/VT323-86.vlw")) {
        Display::useFont("VT323-86");
        tft.setTextDatum(TL_DATUM);
        char hours[] = "--", minutes[] = "--";
        if (valid) {
            snprintf(hours, sizeof(hours), "%02u", static_cast<unsigned>(local.tm_hour) % 24);
            snprintf(minutes, sizeof(minutes), "%02u", static_cast<unsigned>(local.tm_min) % 60);
        }
        tft.setTextColor(hourColor, Theme::BG);
        tft.drawString(hours, HOURS_X, CLOCK_TEXT_Y);
        tft.setTextColor(minuteColor, Theme::BG);
        tft.drawString(minutes, MINUTES_X, CLOCK_TEXT_Y);
    } else {
        // Keeps the display readable during firmware-first upgrades.
        paintNumber(valid ? local.tm_hour : -1, HOURS_X + 4, 14, 6, hourColor);
        paintNumber(valid ? local.tm_min : -1, MINUTES_X + 4, 14, 6, minuteColor);
    }

    if (valid) {
        paintNumber(local.tm_mon + 1, DATE_X, 2, 3, Theme::INK);
        tft.drawFastHLine(DATE_X, 27, 33, Theme::LINE);
        paintNumber(local.tm_mday, DATE_X, 32, 3, Theme::INK_DIM);
    }
    paintSeconds(valid ? local.tm_sec : -1);
    paintColon(valid && local.tm_sec % 2 == 0);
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
    tft.fillRect(x, y, size, size, LED_COLORS[level]);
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
void paintChangedLamps(const BeszelSnapshot& snapshot) {
    for (int i = 0; i < snapshot.deviceCount; ++i) {
        const BeszelDeviceSquare& device = snapshot.devices[i];
        const bool online = device.status == Lamps::Green;
        const uint8_t load = online ? device.load : static_cast<uint8_t>(Lamps::Gray);
        if (load != s_loadPainted[i]) {
            paintLamp(i, snapshot.deviceCount, Lamps::LoadY, load);
            s_loadPainted[i] = load;
        }
        const uint8_t ram = online ? device.ram : static_cast<uint8_t>(Lamps::Gray);
        if (ram != s_ramPainted[i]) {
            paintLamp(i, snapshot.deviceCount, Lamps::RamY, ram);
            s_ramPainted[i] = ram;
        }
    }
    const int probeCount = snapshot.icmpCount + snapshot.tcpCount;
    for (int i = 0; i < probeCount; ++i) {
        const BeszelNetworkPoint& probe = i < snapshot.icmpCount
            ? snapshot.icmp[i] : snapshot.tcp[i - snapshot.icmpCount];
        if (i < BESZEL_MAX_NETWORK_ITEMS && probe.level != s_probePainted[i]) {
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

void sampleHistory(const BeszelSnapshot& snapshot, uint32_t nowMs) {
    if (!s_historyInitialized) {
        memset(s_history, 0xFF, sizeof(s_history));
        s_historyInitialized = true;
        s_lastHistorySampleMs = nowMs - HISTORY_SAMPLE_MS;
    }
    if (static_cast<uint32_t>(nowMs - s_lastHistorySampleMs) < HISTORY_SAMPLE_MS) return;
    s_lastHistorySampleMs = nowMs;
    for (uint8_t i = 0; i < BESZEL_MAX_DEVICES; ++i) {
        s_history[i][s_historyCursor] = i < snapshot.deviceCount && snapshot.devices[i].cpu >= 0
            ? static_cast<uint8_t>(constrain(snapshot.devices[i].cpu, 0, 100)) : 0xFF;
    }
    s_historyCursor = (s_historyCursor + 1) % HISTORY_POINTS;
    if (s_historySamples < HISTORY_POINTS) ++s_historySamples;
}

int selectedIndicatorIndex(const BeszelSnapshot& snapshot, uint32_t nowMs) {
    const int count = static_cast<int>(snapshot.deviceCount) * 4;
    return count ? static_cast<int>((nowMs / 5000UL) % count) : -1;
}

int selectedDeviceIndex(const BeszelSnapshot& snapshot, uint32_t nowMs) {
    const int indicator = selectedIndicatorIndex(snapshot, nowMs);
    return indicator < 0 ? -1 : indicator % snapshot.deviceCount;
}

int selectedMetricIndex(const BeszelSnapshot& snapshot, uint32_t nowMs) {
    const int indicator = selectedIndicatorIndex(snapshot, nowMs);
    return indicator < 0 ? -1 : indicator / snapshot.deviceCount;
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

void paintSelectedValue(const BeszelSnapshot& snapshot, int selected, int metric) {
    if (selected < 0 || selected >= snapshot.deviceCount || metric < 0 || metric > 3) return;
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
    tft.fillRect(6, HISTORY_Y, HISTORY_X - 8, HISTORY_H, Theme::BG);
    Display::useFont("Silkscreen-12");
    tft.setTextDatum(ML_DATUM);
    tft.setTextColor(Theme::INK, Theme::BG);
    tft.drawString(value, 8, HISTORY_Y + HISTORY_H / 2);
}

void paintHistory(const BeszelSnapshot& snapshot, int selected) {
    tft.fillRect(HISTORY_X, HISTORY_Y, HISTORY_W, HISTORY_H, Theme::BG);
    if (selected < 0 || selected >= snapshot.deviceCount || !s_historySamples) return;
    const uint16_t count = s_historySamples;
    const uint16_t start = (s_historyCursor + HISTORY_POINTS - count) % HISTORY_POINTS;
    bool hasPrevious = false;
    int previousX = 0, previousY = 0;
    for (uint16_t i = 0; i < count; ++i) {
        const uint8_t value = s_history[selected][(start + i) % HISTORY_POINTS];
        if (value == 0xFF) {
            hasPrevious = false;
            continue;
        }
        const int x = HISTORY_X + (count <= 1 ? HISTORY_W - 1
            : static_cast<int>(i) * (HISTORY_W - 1) / (HISTORY_POINTS - 1));
        const int y = HISTORY_Y + HISTORY_H - 2
            - static_cast<int>(value) * (HISTORY_H - 4) / 100;
        if (hasPrevious) tft.drawLine(previousX, previousY, x, y, Theme::MINT);
        previousX = x;
        previousY = y;
        hasPrevious = true;
    }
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

void paintCharacter() {
    tft.fillRect(0, CLOCK_RULE_Y + 1, SCREEN_W, SCREEN_H - CLOCK_RULE_Y - 1, Theme::BG);
    tft.setSwapBytes(true);
    tft.pushImage((SCREEN_W - CHARACTER_W) / 2, 78, CHARACTER_W, CHARACTER_H, CHARACTER_RGB565);
    tft.setSwapBytes(false);
}

void paintDeviceGroups(const Settings& settings, const BeszelSnapshot& snapshot, uint8_t beat, uint32_t nowMs) {
    if (allDevicesSteadyGreen(snapshot)) {
        paintCharacter();
        s_characterShown = true;
        s_lastHighlightIndex = selectedIndicatorIndex(snapshot, nowMs);
        s_lastSnapshotStamp = snapshot.fetchedAtMs;
        s_lastDeviceCount = snapshot.deviceCount;
        s_lastProbeCount = snapshot.icmpCount + snapshot.tcpCount;
        s_lastPreferenceCount = settings.devicePreferenceCount;
        memcpy(s_lastPreferences, settings.devicePreferences, sizeof(s_lastPreferences));
        return;
    }
    if (s_characterShown) {
        tft.fillRect(0, CLOCK_RULE_Y + 1, SCREEN_W, SCREEN_H - CLOCK_RULE_Y - 1, Theme::BG);
        paintLabelsAndRules();
        s_characterShown = false;
    } else {
        tft.fillRect(Lamps::BankLeft, CLOCK_RULE_Y + 1, Lamps::BankWidth,
                     PROBE_RULE_Y - CLOCK_RULE_Y - 1, Theme::BG);
        tft.fillRect(Lamps::BankLeft, PROBE_RULE_Y + 1, Lamps::BankWidth,
                     Lamps::FooterY - PROBE_RULE_Y - 1, Theme::BG);
    }
    tft.fillRect(HISTORY_X, HISTORY_Y, SCREEN_W - HISTORY_X, HISTORY_H, Theme::BG);

    paintDeviceTags(settings, snapshot);
    for (int i = 0; i < snapshot.deviceCount; ++i) {
        const BeszelDeviceSquare& device = snapshot.devices[i];
        const bool online = device.status == Lamps::Green;
        paintLamp(i, snapshot.deviceCount, Lamps::LoadY, online ? device.load : static_cast<uint8_t>(Lamps::Gray));
        paintLamp(i, snapshot.deviceCount, Lamps::RamY, online ? device.ram : static_cast<uint8_t>(Lamps::Gray));
    }

    const int probeCount = snapshot.icmpCount + snapshot.tcpCount;
    for (int i = 0; i < probeCount; ++i) {
        const BeszelNetworkPoint& probe = i < snapshot.icmpCount
            ? snapshot.icmp[i] : snapshot.tcp[i - snapshot.icmpCount];
        paintLamp(i, probeCount, Lamps::probeY(i, probeCount), probe.level);
    }

    paintAnimated(snapshot, beat, true);
    // 整块重绘后同步缓存，避免下一帧误判为"已画过"
    for (int i = 0; i < snapshot.deviceCount; ++i) {
        const BeszelDeviceSquare& device = snapshot.devices[i];
        const bool online = device.status == Lamps::Green;
        s_loadPainted[i] = online ? device.load : static_cast<uint8_t>(Lamps::Gray);
        s_ramPainted[i] = online ? device.ram : static_cast<uint8_t>(Lamps::Gray);
    }
    for (int i = 0; i < probeCount && i < BESZEL_MAX_NETWORK_ITEMS; ++i) {
        s_probePainted[i] = i < snapshot.icmpCount ? snapshot.icmp[i].level
            : snapshot.tcp[i - snapshot.icmpCount].level;
    }
    const int metric = selectedMetricIndex(snapshot, nowMs);
    const int selected = selectedDeviceIndex(snapshot, nowMs);
    if (probeCount <= 8) paintHistory(snapshot, selected);
    paintSelectedValue(snapshot, selected, metric);
    paintDeviceHighlight(snapshot, selected, metric);
    s_lastHighlightIndex = selectedIndicatorIndex(snapshot, nowMs);
    s_lastSnapshotStamp = snapshot.fetchedAtMs;
    s_lastDeviceCount = snapshot.deviceCount;
    s_lastProbeCount = probeCount;
    s_lastPreferenceCount = settings.devicePreferenceCount;
    memcpy(s_lastPreferences, settings.devicePreferences, sizeof(s_lastPreferences));
}

void paintFooter(bool fresh, bool wifiConnected) {
    s_lastFresh = fresh;
    s_lastWifi = wifiConnected;
}
} // namespace

void Screen::draw(const Settings& settings, const BeszelSnapshot& snapshot,
                  uint32_t nowMs, bool wifiConnected) {
    Display::clear();
    // 整屏重绘：让缓存失效，保证 paintChangedLamps 首帧会补画所有灯
    memset(s_cpuPainted, 0xFF, sizeof(s_cpuPainted));
    memset(s_netPainted, 0xFF, sizeof(s_netPainted));
    memset(s_loadPainted, 0xFF, sizeof(s_loadPainted));
    memset(s_ramPainted, 0xFF, sizeof(s_ramPainted));
    memset(s_probePainted, 0xFF, sizeof(s_probePainted));
    paintLabelsAndRules();
    timeval utc{};
    gettimeofday(&utc, nullptr);
    s_lastClock = {};
    s_lastTimeValid = LocalClock::read(utc.tv_sec, settings.tzMinutes, s_lastClock);
    paintClock(s_lastTimeValid, s_lastClock);
    sampleHistory(snapshot, nowMs);
    paintDeviceGroups(settings, snapshot, animationBeat(utc, s_lastTimeValid, nowMs), nowMs);
    paintFooter(snapshot.valid && snapshot.fresh && wifiConnected, wifiConnected);
}

void Screen::tick(const Settings& settings, const BeszelSnapshot& snapshot,
                  uint32_t nowMs, bool wifiConnected) {
    tm local{};
    timeval utc{};
    gettimeofday(&utc, nullptr);
    const bool valid = LocalClock::read(utc.tv_sec, settings.tzMinutes, local);
    if (valid != s_lastTimeValid || local.tm_hour != s_lastClock.tm_hour
        || local.tm_min != s_lastClock.tm_min || local.tm_mon != s_lastClock.tm_mon
        || local.tm_mday != s_lastClock.tm_mday) {
        paintClock(valid, local);
        s_lastTimeValid = valid;
        s_lastClock = local;
    } else {
        if (valid && local.tm_sec != s_lastClock.tm_sec) paintSeconds(local.tm_sec);
        if (const bool colonLit = valid && local.tm_sec % 2 == 0; colonLit != s_colonLit) paintColon(colonLit);
        s_lastClock.tm_sec = local.tm_sec;
    }

    const bool preferencesChanged = settings.devicePreferenceCount != s_lastPreferenceCount
        || memcmp(settings.devicePreferences, s_lastPreferences, sizeof(s_lastPreferences)) != 0;
    const uint32_t previousHistorySample = s_lastHistorySampleMs;
    sampleHistory(snapshot, nowMs);
    const int highlight = selectedIndicatorIndex(snapshot, nowMs);
    const bool historySampleChanged = s_lastHistorySampleMs != previousHistorySample;
    const uint8_t beat = animationBeat(utc, valid, nowMs);
    // 只有布局真正变化（设备数/探测数/偏好）才整块重绘；
    // 普通数据刷新只更新变化的灯，避免整块清屏造成闪屏。
    const bool structuralChange = snapshot.deviceCount != s_lastDeviceCount
        || snapshot.icmpCount + snapshot.tcpCount != s_lastProbeCount || preferencesChanged;
    if (structuralChange) {
        paintDeviceGroups(settings, snapshot, beat, nowMs);
    } else if (!s_characterShown && !allDevicesSteadyGreen(snapshot)) {
        paintAnimated(snapshot, beat, false);
        paintChangedLamps(snapshot);
        if (highlight != s_lastHighlightIndex) {
            if (s_lastHighlightIndex >= 0) {
                const int previousMetric = s_lastHighlightIndex / static_cast<int>(snapshot.deviceCount);
                const int previousDevice = s_lastHighlightIndex % static_cast<int>(snapshot.deviceCount);
                eraseHighlight(snapshot, previousDevice, previousMetric);
            }
            paintSelectedValue(snapshot, selectedDeviceIndex(snapshot, nowMs), selectedMetricIndex(snapshot, nowMs));
            paintDeviceHighlight(snapshot, selectedDeviceIndex(snapshot, nowMs), selectedMetricIndex(snapshot, nowMs));
            s_lastHighlightIndex = highlight;
        }
        if (historySampleChanged && snapshot.icmpCount + snapshot.tcpCount <= 8) {
            paintHistory(snapshot, selectedDeviceIndex(snapshot, nowMs));
        }
    }
    s_lastSnapshotStamp = snapshot.fetchedAtMs;

    const bool fresh = snapshot.valid && snapshot.fresh && wifiConnected;
    if (fresh != s_lastFresh || wifiConnected != s_lastWifi) paintFooter(fresh, wifiConnected);
}
