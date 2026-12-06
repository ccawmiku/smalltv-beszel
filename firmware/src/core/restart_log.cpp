#include "restart_log.h"
#include <user_interface.h>

namespace {
constexpr uint32_t RTC_OFFSET = 0;
constexpr uint32_t MAGIC = 0x5354564BUL;  // "STVK"
constexpr uint32_t SUSPICIOUS_UPTIME_SEC = 120;

struct RtcRecord {
    uint32_t magic;
    uint32_t bootCount;
    uint32_t lastUptimeSec;
    uint32_t minUptimeSec;
    uint32_t reason;
    uint32_t checksum;
};

RestartLog::Entry s_entry;
bool s_loaded = false;
bool s_writeFailed = false;
uint32_t s_lastTickSec = 0;

uint32_t checksumOf(const RtcRecord& record) {
    return record.magic ^ record.bootCount ^ (record.lastUptimeSec * 31UL)
        ^ (record.minUptimeSec * 131UL) ^ (record.reason * 8191UL);
}

bool readRecord(RtcRecord& record) {
    if (!ESP.rtcUserMemoryRead(RTC_OFFSET, reinterpret_cast<uint32_t*>(&record), sizeof(record))) {
        return false;
    }
    if (record.magic != MAGIC) return false;
    return checksumOf(record) == record.checksum;
}

bool writeRecord(RtcRecord& record) {
    record.magic = MAGIC;
    record.checksum = checksumOf(record);
    return ESP.rtcUserMemoryWrite(RTC_OFFSET, reinterpret_cast<uint32_t*>(&record), sizeof(record));
}
}  // namespace

void RestartLog::begin() {
    if (s_loaded) return;
    s_loaded = true;

    RtcRecord previous{};
    const bool havePrevious = readRecord(previous);

    uint32_t bootCount = havePrevious ? previous.bootCount : 0;
    const uint32_t lastUptimeSec = havePrevious ? previous.lastUptimeSec : 0;
    uint32_t minUptimeSec = havePrevious ? previous.minUptimeSec : 0xFFFFFFFF;
    if (minUptimeSec == 0xFFFFFFFF) minUptimeSec = 0;

    if (lastUptimeSec > 0 && lastUptimeSec < SUSPICIOUS_UPTIME_SEC
        && (minUptimeSec == 0 || lastUptimeSec < minUptimeSec)) {
        minUptimeSec = lastUptimeSec;
    }

    s_entry.bootCount = static_cast<uint16_t>(bootCount + 1);
    s_entry.lastUptimeSec = static_cast<uint16_t>(lastUptimeSec > 65535 ? 65535 : lastUptimeSec);
    s_entry.reason = static_cast<uint8_t>(ESP.getResetInfoPtr()->reason);
    const String reasonText = ESP.getResetReason();
    strlcpy(s_entry.info, reasonText.c_str(), sizeof(s_entry.info));
    s_entry.minUptimeSec = minUptimeSec;

    RtcRecord record{};
    record.bootCount = bootCount + 1;
    record.lastUptimeSec = lastUptimeSec;
    record.minUptimeSec = minUptimeSec;
    record.reason = s_entry.reason;
    s_writeFailed = !writeRecord(record);
}

const RestartLog::Entry& RestartLog::current() {
    return s_entry;
}

void RestartLog::tick(uint32_t uptimeSec) {
    if (!s_loaded) return;
    // 每 30 秒把本轮存活时长写回 RTC（纯内存操作，不磨损闪存）。
    // 这样即使设备突然复位，下次启动也能知道上一轮跑了多久。
    if (uptimeSec < 10 || uptimeSec - s_lastTickSec < 30) return;
    s_lastTickSec = uptimeSec;

    RtcRecord record{};
    record.bootCount = s_entry.bootCount;
    record.lastUptimeSec = uptimeSec;
    record.minUptimeSec = s_entry.minUptimeSec == 0xFFFFFFFF ? 0 : s_entry.minUptimeSec;
    record.reason = s_entry.reason;
    s_writeFailed = !writeRecord(record);
}

bool RestartLog::writeFailed() {
    return s_writeFailed;
}
