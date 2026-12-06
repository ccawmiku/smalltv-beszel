#pragma once
#include <Arduino.h>

// 复位审计：跨重启记录每次启动原因与上一轮存活时长，
// 便于在无法接串口时通过 /api/state 追溯偶发重启。
namespace RestartLog {
    struct Entry {
        uint32_t bootCount = 0;
        uint32_t lastUptimeSec = 0;  // 上一轮最后一次检查点的整秒数
        uint32_t minUptimeSec = 0;
        bool ok = false;
    };

    // 在 setup() 早期调用：先读出上次记录，再把当前启动写回。
    void begin();
    // 审计检查点写入 RTC 用户内存。
    void tick(uint32_t nowMs);
    void save(uint32_t nowMs);
    const Entry& current();
}
