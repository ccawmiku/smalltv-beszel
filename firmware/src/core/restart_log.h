#pragma once
#include <Arduino.h>

// 复位审计：跨重启记录每次启动原因与上一轮存活时长，
// 便于在无法接串口时通过 /api/state 追溯偶发重启。
namespace RestartLog {
    struct Entry {
        uint16_t bootCount = 0;
        uint16_t lastUptimeSec = 0;   // 上一次运行了多久才重启
        uint8_t reason = 0;           // ESP.getResetInfoPtr()->reason
        char info[24] = "";           // 复位原因文本
        uint32_t minUptimeSec = 0xFFFFFFFF;  // 历史最短存活，用于判断是否周期性
    };

    // 在 setup() 早期调用：先读出上次记录，再把当前启动写回。
    void begin();
    // 在 loop() 中调用：周期性把本轮已运行时长写回，供下次重启时读取。
    void tick(uint32_t uptimeSec);
    const Entry& current();
    // 诊断：日志写盘是否失败（文件系统未挂载或空间不足时会为 true）。
    bool writeFailed();
}
