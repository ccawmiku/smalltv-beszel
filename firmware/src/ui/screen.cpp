#include "screen.h"
#include "config.h"
#include "display.h"
#include "lamps.h"
#include "local_clock.h"
#include "theme.h"
#include <LittleFS.h>
#include <sys/time.h>

namespace {
constexpr int TIME_X = 0;
constexpr int TIME_Y = 2;
constexpr int TIME_W = 236;
constexpr int TIME_H = 67;
constexpr int HOURS_X = 4;
constexpr int MINUTES_X = 88;
constexpr int SECONDS_X = 160;
constexpr int SECONDS_Y = 43;
constexpr int CLOCK_TEXT_Y = 2;
constexpr int COLON_X = 76;
constexpr int DATE_X = 195;
constexpr int EDGE_X = 8;
constexpr int EDGE_W = 225;
constexpr int CLOCK_RULE_Y = 72;
constexpr int PROBE_RULE_Y = 178;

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
    tft.fillRect(SECONDS_X, SECONDS_Y, 34, 23, Theme::BG);
    paintNumber(second, SECONDS_X, SECONDS_Y, 3, Theme::LILAC);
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
        paintNumber(local.tm_mon + 1, DATE_X, 9, 3, Theme::INK);
        tft.drawFastHLine(DATE_X, 34, 33, Theme::LINE);
        paintNumber(local.tm_mday, DATE_X, 39, 3, Theme::INK_DIM);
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

void paintDeviceGroups(const Settings& settings, const BeszelSnapshot& snapshot, uint8_t beat) {
    tft.fillRect(Lamps::BankLeft, CLOCK_RULE_Y + 1, Lamps::BankWidth,
                 PROBE_RULE_Y - CLOCK_RULE_Y - 1, Theme::BG);
    tft.fillRect(Lamps::BankLeft, PROBE_RULE_Y + 1, Lamps::BankWidth,
                 Lamps::FooterY - PROBE_RULE_Y - 1, Theme::BG);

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
    s_lastSnapshotStamp = snapshot.fetchedAtMs;
    s_lastDeviceCount = snapshot.deviceCount;
    s_lastProbeCount = probeCount;
    s_lastPreferenceCount = settings.devicePreferenceCount;
    memcpy(s_lastPreferences, settings.devicePreferences, sizeof(s_lastPreferences));
}

void paintFooter(bool fresh, bool wifiConnected) {
    const uint8_t level = !wifiConnected ? Lamps::Gray : fresh ? Lamps::Green : Lamps::Yellow;
    tft.fillRect(EDGE_X, Lamps::FooterY, EDGE_W, 2, LED_COLORS[level]);
    s_lastFresh = fresh;
    s_lastWifi = wifiConnected;
}
} // namespace

void Screen::draw(const Settings& settings, const BeszelSnapshot& snapshot,
                  uint32_t nowMs, bool wifiConnected) {
    Display::clear();
    paintLabelsAndRules();
    timeval utc{};
    gettimeofday(&utc, nullptr);
    s_lastClock = {};
    s_lastTimeValid = LocalClock::read(utc.tv_sec, settings.tzMinutes, s_lastClock);
    paintClock(s_lastTimeValid, s_lastClock);
    paintDeviceGroups(settings, snapshot, animationBeat(utc, s_lastTimeValid, nowMs));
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

    const uint8_t beat = animationBeat(utc, valid, nowMs);
    const bool preferencesChanged = settings.devicePreferenceCount != s_lastPreferenceCount
        || memcmp(settings.devicePreferences, s_lastPreferences, sizeof(s_lastPreferences)) != 0;
    if (snapshot.fetchedAtMs != s_lastSnapshotStamp || snapshot.deviceCount != s_lastDeviceCount
        || snapshot.icmpCount + snapshot.tcpCount != s_lastProbeCount || preferencesChanged) {
        paintDeviceGroups(settings, snapshot, beat);
    } else {
        paintAnimated(snapshot, beat, false);
    }

    const bool fresh = snapshot.valid && snapshot.fresh && wifiConnected;
    if (fresh != s_lastFresh || wifiConnected != s_lastWifi) paintFooter(fresh, wifiConnected);
}
