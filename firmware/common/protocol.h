#pragma once
// Shared packet format: wearable -> hub over ESP-NOW (T06).
// Both firmwares include this file, so the two sides always agree.
#include <stdint.h>

enum EventType : uint8_t {
  EVT_HEARTBEAT = 0,  // "I'm alive" + current state, sent every few seconds
  EVT_FALL      = 1   // a fall was detected on the device
};

typedef struct __attribute__((packed)) {
  uint8_t  deviceId;    // which wearable (1, 2, ...)
  uint8_t  eventType;   // EventType
  float    fallScore;   // 0.0 - 1.0 confidence from the detector
  float    accMagG;     // acceleration magnitude in g (for dashboard)
  uint32_t uptimeMs;
} FallPacket;
