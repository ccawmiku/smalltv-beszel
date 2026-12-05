#include "restart_log.h"
#include <LittleFS.h>
#include <user_interface.h>
#include <stdio.h>

namespace {
constexpr const char* LOG_PATH = "/restart.log";
constexpr uint32_t SUSPICIOUS_UPTIME_SEC = 120;  // 低于此值的存活视为可疑
RestartLog::Entry s_entry;
bool s_loaded = false;
bool s_mounted = false;
bool s_writeFailed = false;

// 每次启动写一行，保留最近 6 行，避免反复读写磨损闪存。
bool recordBoot(uint16_t bootCount, uint32_t lastUptimeSec, uint8_t reason, const char* info,
                uint32_t minUptimeSec) {
    if (!s_mounted) return false;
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
    snprintf(line, sizeof(line), "boot=%u up=%lu min=%lu r=%u %s\n",
             static_cast<unsigned>(bootCount), static_cast<unsigned long>(lastUptimeSec),
             static_cast<unsigned long>(minUptimeSec == 0xFFFFFFFF ? 0 : minUptimeSec),
             static_cast<unsigned>(reason), info ? info : "");
    history += line;

    File file = LittleFS.open(LOG_PATH, "w");
    if (!file) {
        s_writeFailed = true;
        return false;
    }
    file.print(history);
    file.close();
    return true;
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
        if (sscanf(line.c_str(), "boot=%u up=%lu min=%lu r=%u", &boot, &up, &minUp, &reason) >= 3) {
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
    // 挂载文件系统。begin() 可能在 Storage::begin() 之前被调用，
    // 因此这里自己确保挂载，并把结果记下来供诊断读取。
    s_mounted = LittleFS.begin() || LittleFS.exists("/") || LittleFS.open("/", "r");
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

bool RestartLog::writeFailed() {
    return s_writeFailed;
}

const RestartLog::Entry& RestartLog::current() {
    return s_entry;
}

void RestartLog::tick(uint32_t uptimeSec) {
    if (!s_loaded) return;
    // 首次在 60 秒时落盘，之后每 60 秒刷新一次本轮存活时长。
    // 这样即使设备短命重启，也能留下"上轮跑了多久"的证据。
    static uint32_t lastWriteSec = 0;
    if (uptimeSec < 60 || uptimeSec - lastWriteSec < 60) return;
    lastWriteSec = uptimeSec;

    const uint32_t minUptime = (s_entry.minUptimeSec == 0 || s_entry.minUptimeSec == 0xFFFFFFFF)
        ? 0 : s_entry.minUptimeSec;
    recordBoot(s_entry.bootCount, uptimeSec, s_entry.reason, s_entry.info, minUptime);
}
