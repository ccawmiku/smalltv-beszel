#include "restart_log.h"
#include "reset_trace.h"
#include <user_interface.h>

namespace {
// RTC words 0–31 are reserved for OTA eboot, and 124–127 hold ResetTrace.
constexpr uint32_t FIRST_WORD = 32;
constexpr uint32_t MAGIC = 0x53545602;

struct Record {
    uint32_t magic;
    uint32_t sequence;
    uint32_t bootCount;
    uint32_t uptimeSec;
    uint32_t minUptimeSec;
    uint32_t checksum;
};
constexpr uint32_t RECORD_WORDS = sizeof(Record) / sizeof(uint32_t);
static_assert(FIRST_WORD + 2 * RECORD_WORDS <= 124, "restart log must fit beside reset trace");

RestartLog::Entry entry;
uint32_t sequence = 0;
uint32_t lastSaveMs = 0;
uint64_t elapsedMs = 0;

uint32_t checksum(const Record& record) {
    const uint32_t values[] = {record.magic, record.sequence, record.bootCount,
                               record.uptimeSec, record.minUptimeSec};
    uint32_t hash = 2166136261U;
    for (const uint32_t value : values) hash = (hash ^ value) * 16777619U;
    return hash;
}

bool read(uint32_t slot, Record& record) {
    return ESP.rtcUserMemoryRead(FIRST_WORD + slot * RECORD_WORDS,
                                 reinterpret_cast<uint32_t*>(&record), sizeof(record))
        && record.magic == MAGIC && record.checksum == checksum(record);
}
}  // namespace

void RestartLog::begin() {
    Record records[2]{};
    const bool first = read(0, records[0]);
    const bool second = read(1, records[1]);
    if (ESP.getResetInfoPtr()->reason != REASON_DEFAULT_RST && (first || second)) {
        const Record& record = second && (!first ||
            static_cast<int32_t>(records[1].sequence - records[0].sequence) > 0)
            ? records[1] : records[0];
        sequence = record.sequence;
        entry.bootCount = record.bootCount;
        entry.lastUptimeSec = record.uptimeSec;
        // A startup breadcrumb can be newer than the first loop checkpoint.
        if (record.uptimeSec < 60) {
            entry.lastUptimeSec = max(record.uptimeSec, ResetTrace::previousMillis() / 1000U);
        }
        entry.minUptimeSec = record.minUptimeSec;
        if (entry.lastUptimeSec && (!entry.minUptimeSec || entry.lastUptimeSec < entry.minUptimeSec)) {
            entry.minUptimeSec = entry.lastUptimeSec;
        }
    } else {
        uint32_t empty = 0;
        ESP.rtcUserMemoryWrite(FIRST_WORD, &empty, sizeof(empty));
        ESP.rtcUserMemoryWrite(FIRST_WORD + RECORD_WORDS, &empty, sizeof(empty));
    }

    ++entry.bootCount;
    // Zero the current boot's uptime even if it resets before the first tick.
    save(0);
}

void RestartLog::save(uint32_t nowMs) {
    elapsedMs += static_cast<uint32_t>(nowMs - lastSaveMs);
    lastSaveMs = nowMs;
    Record record{MAGIC, sequence + 1, entry.bootCount,
                  static_cast<uint32_t>(elapsedMs / 1000U), entry.minUptimeSec, 0};
    record.checksum = checksum(record);
    const uint32_t offset = FIRST_WORD + (record.sequence & 1U) * RECORD_WORDS;
    entry.ok = ESP.rtcUserMemoryWrite(offset, reinterpret_cast<uint32_t*>(&record), sizeof(record));
    if (entry.ok) sequence = record.sequence;
}

void RestartLog::tick(uint32_t nowMs) {
    const uint32_t interval = elapsedMs < 60000U ? 1000U : 5000U;
    if (nowMs - lastSaveMs >= interval) save(nowMs);
}

const RestartLog::Entry& RestartLog::current() {
    return entry;
}
