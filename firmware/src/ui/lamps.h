#pragma once
#include <stdint.h>

namespace Lamps {
    enum : uint8_t { Green, Yellow, Red, Gray, Dim };

    constexpr int Columns = 10;
    constexpr int BankLeft = 51;
    constexpr int BankWidth = 182;
    constexpr int ProbePitch = 11;
    constexpr int CpuY = 102;
    constexpr int LoadY = 123;
    constexpr int RamY = 144;
    constexpr int NetY = 165;
    constexpr int ProbeY = 190;
    constexpr int FooterY = 234;
    constexpr uint32_t BeatMs = 125;
    constexpr int64_t NetBlinkAboveBPS = 500000;

    constexpr int columns(int count) {
        if (count <= Columns) return count;
        const int rows = (count + Columns - 1) / Columns;
        return (count + rows - 1) / rows;
    }
    constexpr int size(int count) { return count <= 4 ? 19 : count <= 7 ? 16 : 13; }
    constexpr int x(int index, int count) {
        const int cols = columns(count);
        const int span = BankWidth - size(count);
        if (cols <= 1) return BankLeft + span / 2;
        return BankLeft + ((index % cols) * span + (cols - 1) / 2) / (cols - 1);
    }
    constexpr int y(int center, int count) { return center - size(count) / 2; }
    constexpr int probeY(int index, int count) { return ProbeY + (index / columns(count)) * ProbePitch; }

    constexpr uint8_t beat(uint64_t clockMs) {
        return (clockMs / BeatMs) % 4;
    }

    inline uint8_t cpu(uint8_t status, int percent, uint8_t beatIndex) {
        // 掉线（Red）表示"没有数据"，显示灰色；仅保留 pending/warn 的黄色提示。
        if (status == Red) return Gray;
        if (status != Green) return status == Yellow ? Yellow : Gray;
        if (percent < 0 || percent > 100) return Gray;
        if (percent <= 15) return Green;
        const bool lit = percent <= 40 ? beatIndex < 2 : beatIndex % 2 == 0;
        if (!lit) return Dim;
        if (percent > 90) return Red;
        if (percent > 75) return Yellow;
        return Green;
    }

    inline uint8_t network(uint8_t status, int64_t bytesPerSecond, uint8_t beatIndex) {
        if (status != Green || bytesPerSecond < 0) return Gray;
        if (bytesPerSecond == 0) return Dim;
        return bytesPerSecond <= NetBlinkAboveBPS || beatIndex % 2 == 0 ? Green : Dim;
    }

    // Used when the bridge predates the combined severity field.
    inline uint8_t probe(bool available, float loss, int latency, bool tcp) {
        if (!available || (latency <= 0 && loss <= 0)) return Gray;
        if (loss > 20 || latency > (tcp ? 2000 : 500)) return Red;
        if (loss > 0 || latency > (tcp ? 500 : 100)) return Yellow;
        return latency > 0 && loss == 0 ? Green : Gray;
    }
}
