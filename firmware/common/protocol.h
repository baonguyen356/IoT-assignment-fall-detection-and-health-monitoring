#pragma once
// Shared packet format: wearable -> hub over ESP-NOW (T06).
// Both firmwares include this file, so the two sides always agree.
#include <stdint.h>

enum EventType : uint8_t {
  EVT_HEARTBEAT = 0,  // "I'm alive" + current state, sent every few seconds
  EVT_FALL      = 1   // a fall was detected on the device
};

typedef struct __attribute__((packed)) {
  uint8_t  deviceId;
  uint8_t  eventType;
  float    fallScore;
  float    accMagG;
  uint32_t uptimeMs;
  int16_t  heartRate;   // BPM (0 = chưa đo được)
  int16_t  spo2;        // % SpO2 (0 = chưa đo được)
} FallPacket;
