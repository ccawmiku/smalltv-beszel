#pragma once
#include <stdint.h>

namespace ResetTrace {
    enum class Stage : uint32_t {
        Unknown, Display, Storage, Wifi, Time, Web, Fetch, Draw, Running,
        SettingsRestart, ImportRestart, ManualRestart, OtaRestart
    };

    void begin();
    void mark(Stage stage);
    const char* previousStage();
    uint32_t previousMillis();
}
