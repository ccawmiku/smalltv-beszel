#pragma once
#include <Arduino.h>
#include "beszel.h"

bool mainApMode();
bool mainWifiConnected();
String mainIpAddress();
const char* mainDevicePassword();
const char* mainWebPassword();
const char* mainSetupApSsid();
uint32_t mainUptimeSeconds();
uint32_t mainWifiRecoveries();
uint32_t mainLastRefreshMs();
int mainLastBridgeHttp();
const BeszelSnapshot* mainBeszelSnapshot();
void mainTriggerRefresh();
void mainSettingsChanged();
