#pragma once
#include <Arduino.h>
#include "storage.h"

// 路由器离线自动唤醒。
//
// 时序（与后台设置一致）：
//   在线时每 5 秒探测一次目标地址；
//   连续 30 秒探测失败 -> 屏幕右下角显示 30 秒红色倒计时；
//   倒计时结束仍离线 -> 发送魔术包，进入 300 秒等待，期间每 15 秒重发一次；
//   300 秒内恢复在线即清除提示；否则整轮再试一次，两轮都失败则停在 RT FAILED。
namespace Netwatch {
    enum State : uint8_t { StateOnline, StateCounting, StateWaking, StateFailed };

    // 设置变化时重新应用配置。
    void configure(const Settings& settings);
    // 主循环调用，内部按 5 秒节奏探测。
    void tick(uint32_t nowMs, bool wifiConnected);
    // 右下角提示文本；返回 nullptr 表示无需显示。
    const char* label();
    // 提示颜色（红色或琥珀色）。
    uint16_t color();
    // 当前状态，供诊断上报。
    State state();
    // 已发送的魔术包数量。
    uint32_t sentPackets();
}
