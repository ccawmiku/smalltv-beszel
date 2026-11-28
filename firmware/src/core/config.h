#pragma once

// SmallTV-Ultra physical configuration.
static constexpr uint16_t SCREEN_W = 240;
static constexpr uint16_t SCREEN_H = 240;

// Backlight is active-low PWM on GPIO5.
static constexpr uint16_t BL_FULL = 0;
static constexpr uint16_t BL_OFF = 1023;

static constexpr const char* SETUP_AP_SSID = "smalltv-beszel-setup";
static constexpr const char* MDNS_HOSTNAME = "smalltv-beszel";

static constexpr uint32_t DEFAULT_REFRESH_SEC = 30;
static constexpr uint8_t DEFAULT_BRIGHTNESS = 80;
static constexpr int16_t DEFAULT_TZ_MINUTES = 480;
