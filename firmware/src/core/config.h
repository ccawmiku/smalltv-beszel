#pragma once

// SmallTV-Ultra physical configuration.
static constexpr uint16_t SCREEN_W = 240;
static constexpr uint16_t SCREEN_H = 240;

// Backlight is active-low PWM on GPIO5.
static constexpr uint16_t BL_FULL = 0;
static constexpr uint16_t BL_OFF = 1023;

static constexpr const char* MDNS_HOSTNAME = "smalltv-beszel";

static constexpr uint32_t DEFAULT_REFRESH_SEC = 30;
static constexpr uint8_t DEFAULT_BRIGHTNESS = 80;
static constexpr int16_t DEFAULT_TZ_MINUTES = 480;

// 路由器离线自动唤醒的默认目标。
static constexpr const char* DEFAULT_PING_HOST = "192.168.1.1";
// 同时预填"当前使用的 MAC"和"网卡硬件永久 MAC"：
// 这台路由器的网卡 MAC 被改过，关机后固件可能按其中任意一个匹配魔术包。
static constexpr const char* DEFAULT_WOL_MACS =
    "50:D2:F5:AA:BB:C0,4C:36:4E:45:F8:17";
