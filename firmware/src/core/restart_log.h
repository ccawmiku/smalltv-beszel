#pragma once
#include <Arduino.h>

// 复位审计：记录每次启动原因与上一轮存活时长，便于在无法接串口时追溯偶发重启。
//
// 注意：这里**绝不写闪存**。审计数据放在 ESP8266 的 RTC 用户内存里，
// 它能在软重启、看门狗复位后保留，只在完全断电时丢失。
// 早期版本把日志写到 LittleFS 且每分钟重写一次，会持续磨损文件系统，
// 导致运行数小时后字体加载失败并进入重启循环。
namespace RestartLog {
    struct Entry {
        uint16_t bootCount = 0;
        uint16_t lastUptimeSec = 0;   // 上一次运行了多久才重启
        uint8_t reason = 0;           // ESP.getResetInfoPtr()->reason
        char info[24] = "";           // 复位原因文本
        uint32_t minUptimeSec = 0xFFFFFFFF;  // 历史最短存活，用于判断是否周期性
    };

    // 在 setup() 早期调用：先读出上次记录，再把当前启动写回 RTC。
    void begin();
    // 在 loop() 中调用：周期性把本轮已运行时长写回 RTC（不碰闪存）。
    void tick(uint32_t uptimeSec);
    const Entry& current();
    // 诊断：最后一次写 RTC 是否成功。
    bool writeFailed();
}
