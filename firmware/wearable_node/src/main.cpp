// Wearable node: MPU6050 (I2C) -> fall detector -> ESP-NOW -> hub.
// Covers: T04 (AI on device), T06 (ESP-NOW). Data-collection mode supports T05.
#include <Arduino.h>
#include <Wire.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include "protocol.h"
#include "config.h"
#include "fall_detector.h"

#define MPU_ADDR 0x68
static uint8_t BROADCAST[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};

static bool readImu(Sample &s) {
  Wire.beginTransmission(MPU_ADDR); Wire.write(0x3B); Wire.endTransmission(false);
  if (Wire.requestFrom(MPU_ADDR, (uint8_t)6) != 6) return false;
  int16_t x = (Wire.read() << 8) | Wire.read();
  int16_t y = (Wire.read() << 8) | Wire.read();
  int16_t z = (Wire.read() << 8) | Wire.read();
  s.ax = x / 16384.0f; s.ay = y / 16384.0f; s.az = z / 16384.0f;  // +-2g range
  return true;
}

static void sendPacket(uint8_t type, float score, float accMag) {
  FallPacket p = { DEVICE_ID, type, score, accMag, millis() };
  esp_now_send(BROADCAST, (uint8_t*)&p, sizeof(p));
}

static void onEspNowSent(const wifi_tx_info_t *info, esp_now_send_status_t status) {
  Serial.printf("[ESP-NOW] %s\n", status == ESP_NOW_SEND_SUCCESS ? "OK" : "FAIL");
}

void setup() {
  Serial.begin(115200);
  Wire.begin(SDA_PIN, SCL_PIN);
  Wire.beginTransmission(MPU_ADDR); Wire.write(0x6B); Wire.write(0); Wire.endTransmission(); // wake up

  WiFi.mode(WIFI_STA);
  esp_wifi_set_channel(WIFI_CHANNEL, WIFI_SECOND_CHAN_NONE);
  if (esp_now_init() != ESP_OK) { Serial.println("ESP-NOW init failed"); return; }

  esp_now_register_send_cb(onEspNowSent);
  
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, BROADCAST, 6);
  peer.channel = WIFI_CHANNEL; peer.encrypt = false;
  esp_now_add_peer(&peer);
#ifdef COLLECT_MODE
  Serial.println("ax,ay,az");   // header for ml/collect_data.py
#endif
}

void loop() {
  static uint32_t lastSample = 0, lastBeat = 0, lastFall = 0;
  uint32_t now = millis();
  if (now - lastSample < 1000 / SAMPLE_RATE_HZ) return;
  lastSample = now;

  Sample s;
  if (!readImu(s)) return;
  float m = sqrtf(s.ax*s.ax + s.ay*s.ay + s.az*s.az);

#ifdef COLLECT_MODE
  Serial.printf("%.4f,%.4f,%.4f\n", s.ax, s.ay, s.az);
  return;
#endif

  detectorPush(s);
  if (detectorWindowReady()) {
    float score = detectorScore();
    if (score > 0.8f && now - lastFall > 5000) {   // 5 s cooldown
      lastFall = now;
      Serial.printf("FALL! score=%.2f\n", score);
      sendPacket(EVT_FALL, score, m);
      // TODO(M1): local feedback - buzzer/LED, maybe a "cancel" button (false alarm)
    }
  }
  if (now - lastBeat > HEARTBEAT_MS) {
    lastBeat = now;
    sendPacket(EVT_HEARTBEAT, 0.0f, m);
  }
}
