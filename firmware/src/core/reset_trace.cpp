#include "reset_trace.h"
#include <Arduino.h>

namespace {
// Arduino eboot uses the first 32 words of RTC user memory.
constexpr uint32_t OFFSET = 124;
constexpr uint32_t MAGIC = 0x53545231;

struct Record {
    uint32_t magic;
    uint32_t stage;
    uint32_t ms;
    uint32_t check;
};
static_assert(OFFSET * 4 + sizeof(Record) == 512, "trace must fit in RTC user memory");

Record previous{};

uint32_t check(const Record& record) {
    return record.magic ^ (record.stage * 2654435761U) ^ record.ms;
}
}

void ResetTrace::begin() {
    Record record{};
    if (ESP.rtcUserMemoryRead(OFFSET, reinterpret_cast<uint32_t*>(&record), sizeof(record))
        && record.magic == MAGIC && record.check == check(record)
        && record.stage <= static_cast<uint32_t>(Stage::OtaRestart)) {
        previous = record;
    }
    mark(Stage::Display);
}

void ResetTrace::mark(Stage stage) {
    Record record{MAGIC, static_cast<uint32_t>(stage), millis(), 0};
    record.check = check(record);
    ESP.rtcUserMemoryWrite(OFFSET, reinterpret_cast<uint32_t*>(&record), sizeof(record));
}

const char* ResetTrace::previousStage() {
    switch (static_cast<Stage>(previous.stage)) {
        case Stage::Display: return "startup_display";
        case Stage::Storage: return "startup_storage";
        case Stage::Wifi: return "startup_wifi";
        case Stage::Time: return "startup_time";
        case Stage::Web: return "startup_web";
        case Stage::Fetch: return "bridge_fetch";
        case Stage::Draw: return "startup_draw";
        case Stage::Running: return "running";
        case Stage::SettingsRestart: return "settings_restart";
        case Stage::ImportRestart: return "import_restart";
        case Stage::ManualRestart: return "manual_restart";
        case Stage::OtaRestart: return "ota_completed";
        case Stage::Unknown: return "unknown";
    }
    return "unknown";
}

uint32_t ResetTrace::previousMillis() {
    return previous.ms;
}
