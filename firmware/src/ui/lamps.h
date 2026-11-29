#pragma once
#include <stdint.h>

namespace Lamps {
    enum : uint8_t { Green, Yellow, Red, Gray, Dim };

    constexpr int Columns = 10;
    constexpr int BankLeft = 52;
    constexpr int BankWidth = 175;
    constexpr int ProbePitch = 15;
    constexpr int CpuY = 87;
    constexpr int LoadY = 109;
    constexpr int RamY = 131;
    constexpr int NetY = 153;
    constexpr int ProbeY = 178;
    constexpr int FooterY = 234;

    constexpr int columns(int count) {
        if (count <= Columns) return count;
        const int rows = (count + Columns - 1) / Columns;
        return (count + rows - 1) / rows;
    }
    constexpr int size(int count) { return count <= 4 ? 17 : count <= 7 ? 15 : 13; }
    constexpr int pitch(int count) { return count <= 4 ? 26 : count <= 7 ? 22 : 17; }
    constexpr int x(int index, int count) {
        const int cols = columns(count);
        const int spacing = pitch(cols);
        return BankLeft + (BankWidth - (cols - 1) * spacing - size(count)) / 2
             + index % cols * spacing;
    }
    constexpr int y(int center, int count) { return center - size(count) / 2; }
    constexpr int probeY(int index, int count) { return ProbeY + (index / columns(count)) * ProbePitch; }

    inline bool lit(uint32_t nowMs, uint32_t halfPeriod) {
        return (nowMs / halfPeriod) % 2 == 0;
    }

    inline uint8_t cpu(uint8_t status, int percent, uint32_t nowMs) {
        if (status != Green) return status;
        if (percent < 0 || percent > 100) return Gray;
        if (percent <= 15) return Green;
        const uint32_t halfPeriod = percent <= 40 ? 1000 : 600;
        if (!lit(nowMs, halfPeriod)) return Dim;
        if (percent > 90) return Red;
        if (percent > 75) return Yellow;
        return Green;
    }

    inline uint8_t network(uint8_t status, int64_t bytesPerSecond, uint32_t nowMs) {
        if (status != Green || bytesPerSecond < 0) return Gray;
        if (bytesPerSecond == 0) return Dim;
        const uint32_t halfPeriod = bytesPerSecond < 125000 ? 1000 : 600;
        return lit(nowMs, halfPeriod) ? Green : Dim;
    }

    // Used when the bridge predates the combined severity field.
    inline uint8_t probe(bool available, float loss, int latency, bool tcp) {
        if (!available || (latency <= 0 && loss <= 0)) return Gray;
        if (loss > 20 || latency > (tcp ? 2000 : 500)) return Red;
        if (loss > 0 || latency > (tcp ? 500 : 100)) return Yellow;
        return latency > 0 && loss == 0 ? Green : Gray;
    }
}
