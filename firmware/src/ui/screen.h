#pragma once
#include <Arduino.h>
#include "beszel.h"
#include "storage.h"

namespace Screen {
    void draw(const Settings& settings, const BeszelSnapshot& snapshot, uint32_t nowMs, bool wifiConnected);
    void tick(const Settings& settings, const BeszelSnapshot& snapshot, uint32_t nowMs, bool wifiConnected);
    void invalidateData();
}
