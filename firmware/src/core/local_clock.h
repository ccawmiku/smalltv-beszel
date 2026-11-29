#pragma once
#include <stdint.h>
#include <time.h>

namespace LocalClock {
    constexpr time_t MIN_EPOCH = 1000000000;

    inline bool read(time_t epoch, int16_t offsetMinutes, tm& local) {
        if (epoch <= MIN_EPOCH) return false;
        const time_t adjusted = epoch + static_cast<int32_t>(offsetMinutes) * 60;
        return gmtime_r(&adjusted, &local) != nullptr;
    }

    inline bool inNightWindow(uint16_t minute, uint16_t start, uint16_t end) {
        if (start == end) return false;
        if (start < end) return minute >= start && minute < end;
        return minute >= start || minute < end;
    }
}
