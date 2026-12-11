#pragma once
#include <Arduino.h>

// Wi-Fi setup + CoreIOT telemetry. Same connection flow as the lab web-server project:
//   AP only -> /connect -> AP+STA (10 s) -> connected (page gets the IP, then the AP is switched off) | failed (back to AP)
//   BOOT button = back to setup mode (AP only). One FreeRTOS task (core 0) owns Wi-Fi mode and MQTT,
//   so a slow connect never delays the 50 Hz sampling in loop().

enum CloudConn : uint8_t { CLOUD_IDLE, CLOUD_CONNECTING, CLOUD_CONNECTED, CLOUD_FAILED };

struct CloudStatus {
  CloudConn state;
  bool      wifiUp;
  bool      mqttUp;
  int       rssi;
  String    ssid;
  String    ip;
  bool      apUp;
};

void        cloudBegin();                                   // call after WiFi.mode(WIFI_AP_STA) + softAP
void        cloudOnWindow(float minG, float maxG, float score);
void        cloudOnFall(float score);                       // publishes fall=true right away
CloudStatus cloudStatus();
// Called by the web handler. Empty host/token/port = keep the current value.
void        cloudRequestConnect(const String &ssid, const String &pass, const String &host, uint16_t port, const String &token);
void        cloudMarkDelivered();                           // the settings page has received "connected + IP"
