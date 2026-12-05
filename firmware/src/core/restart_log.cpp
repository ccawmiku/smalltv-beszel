#include "restart_log.h"
#include <LittleFS.h>
#include <user_interface.h>
#include <stdio.h>

namespace {
constexpr const char* LOG_PATH = "/restart.log";
constexpr uint32_t SUSPICIOUS_UPTIME_SEC = 120;  // 低于此值的存活视为可疑
RestartLog::Entry s_entry;
bool s_loaded = false;

// 每次启动写一行，保留最近 6 行，避免反复读写磨损闪存。
void recordBoot(uint16_t bootCount, uint32_t lastUptimeSec, uint8_t reason, const char* info,
                uint32_t minUptimeSec) {
    String history;
    if (LittleFS.exists(LOG_PATH)) {
        File existing = LittleFS.open(LOG_PATH, "r");
        if (existing) {
            history = existing.readString();
            existing.close();
        }
    }
    // 只保留最后 5 行旧记录，加上本次共 6 行
    int lines = 0;
    int cut = history.length();
    for (int i = static_cast<int>(history.length()) - 1; i >= 0; --i) {
        if (history[i] == '\n' && ++lines == 5) {
            cut = i + 1;
            break;
        }
    }
    if (cut > 0 && cut <= static_cast<int>(history.length())) history.remove(0, cut);

    char line[96];
    snprintf(line, sizeof(line), "boot=%u up=%lus min=%lus r=%u %s\n",
             static_cast<unsigned>(bootCount), static_cast<unsigned long>(lastUptimeSec),
             static_cast<unsigned long>(minUptimeSec == 0xFFFFFFFF ? 0 : minUptimeSec),
             static_cast<unsigned>(reason), info ? info : "");
    history += line;

    File file = LittleFS.open(LOG_PATH, "w");
    if (file) {
        file.print(history);
        file.close();
    }
}

// 从历史行里恢复上次启动信息与最短存活时长。
void parseHistory(uint16_t& bootCount, uint32_t& lastUptimeSec, uint32_t& minUptimeSec) {
    if (!LittleFS.exists(LOG_PATH)) return;
    File file = LittleFS.open(LOG_PATH, "r");
    if (!file) return;
    while (file.available()) {
        const String line = file.readStringUntil('\n');
        unsigned boot = 0;
        unsigned long up = 0;
        unsigned long minUp = 0;
        unsigned reason = 0;
        if (sscanf(line.c_str(), "boot=%u up=%lul min=%lul r=%u", &boot, &up, &minUp, &reason) >= 3) {
            bootCount = static_cast<uint16_t>(boot);
            lastUptimeSec = static_cast<uint32_t>(up);
            if (minUp && minUp < minUptimeSec) minUptimeSec = static_cast<uint32_t>(minUp);
        }
    }
    file.close();
    if (minUptimeSec == 0xFFFFFFFF) minUptimeSec = 0;
}
}  // namespace

void RestartLog::begin() {
    if (s_loaded) return;
    s_loaded = true;

    uint16_t bootCount = 0;
    uint32_t lastUptimeSec = 0;
    uint32_t minUptimeSec = 0xFFFFFFFF;
    // 必须自己确保文件系统已挂载：本函数在 Storage::begin() 之前调用，
    // 否则写日志会静默失败。
    LittleFS.begin();
    parseHistory(bootCount, lastUptimeSec, minUptimeSec);
    if (minUptimeSec == 0xFFFFFFFF) minUptimeSec = 0;

    // 上一次运行不足阈值时，把它计入"最短存活"，便于识别周期性重启
    if (lastUptimeSec > 0 && lastUptimeSec < SUSPICIOUS_UPTIME_SEC
        && (minUptimeSec == 0 || lastUptimeSec < minUptimeSec)) {
        minUptimeSec = lastUptimeSec;
    }

    s_entry.bootCount = static_cast<uint16_t>(bootCount + 1);
    s_entry.lastUptimeSec = lastUptimeSec;
    s_entry.reason = static_cast<uint8_t>(ESP.getResetInfoPtr()->reason);
    const String reasonText = ESP.getResetReason();
    strlcpy(s_entry.info, reasonText.c_str(), sizeof(s_entry.info));
    s_entry.minUptimeSec = minUptimeSec;

    // 把本次启动记入历史（此时 lastUptime 仍是上一次的值）
    recordBoot(s_entry.bootCount, lastUptimeSec, s_entry.reason, s_entry.info, minUptimeSec);
}

const RestartLog::Entry& RestartLog::current() {
    return s_entry;
}

void RestartLog::tick(uint32_t uptimeSec) {
    if (!s_loaded) return;
    // 每 5 分钟落盘一次本轮存活时长，掉电或复位后仍能知道上轮跑了多久。
    static uint32_t lastWriteSec = 0;
    if (uptimeSec < 60 || uptimeSec - lastWriteSec < 300) return;
    lastWriteSec = uptimeSec;

    const uint32_t minUptime = (s_entry.minUptimeSec == 0 || s_entry.minUptimeSec == 0xFFFFFFFF)
        ? 0 : s_entry.minUptimeSec;
    recordBoot(s_entry.bootCount, uptimeSec, s_entry.reason, s_entry.info, minUptime);
}
