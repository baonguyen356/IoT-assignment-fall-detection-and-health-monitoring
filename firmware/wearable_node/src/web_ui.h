#pragma once
#include <stdint.h>

// Phone dashboard served by the wearable itself (Wi-Fi access point + tiny web server).
void webBegin();                                         // call after WiFi.mode(WIFI_AP_STA) + softAP
void webLoop();                                          // call very often (top of loop())
void webOnWindow(float minG, float maxG, float score);   // once per 2 s window
void webOnFall(uint32_t uptimeMs);                       // when a fall alarm fires
