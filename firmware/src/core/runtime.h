#pragma once
#include <Arduino.h>
#include "beszel.h"

bool mainApMode();
bool mainWifiConnected();
String mainIpAddress();
uint32_t mainUptimeSeconds();
uint32_t mainLastRefreshMs();
int mainLastBridgeHttp();
const BeszelSnapshot* mainBeszelSnapshot();
void mainTriggerRefresh();
void mainSettingsChanged();
void mainApplyTimezone(int16_t tzMinutes);
