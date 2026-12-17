// Wearable node: MPU6050 fall detection plus optional MAX30102 heart rate -> ESP-NOW -> hub.
// Covers: T04 (AI on device), T06 (ESP-NOW). Data-collection mode supports T05.
#include <Arduino.h>
#include <Wire.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include "protocol.h"
#include "config.h"
#include "fall_detector.h"
#include "heart_rate.h"
#include "web_ui.h"
#include "cloud.h"

#define MPU_ADDR 0x68
static uint8_t BROADCAST[6] = {0x68, 0xFE, 0x71, 0x88, 0x5B, 0xBC};

// Scale factor so that |a| = 1.00 g at rest (measured at boot, see calibrateScale()).
// Cheap MPU6050 boards are often a few % off (e.g. 1.05 g measured at rest).
static float gScale = 1.0f;

static void mpuWrite(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(MPU_ADDR); Wire.write(reg); Wire.write(val); Wire.endTransmission();
}

static void mpuInit() {
  mpuWrite(0x6B, 0x00);                  // wake up
  mpuWrite(0x1C, ACC_FS_SEL << 3);       // accel range: +-8 g
  mpuWrite(0x1A, 0x03);                  // digital low-pass ~44 Hz
}

// Raw read, in g, WITHOUT calibration scale.
static bool readImuRaw(Sample &s) {
  Wire.beginTransmission(MPU_ADDR); Wire.write(0x3B); Wire.endTransmission(false);
  if (Wire.requestFrom(MPU_ADDR, (uint8_t)6) != 6) return false;
  int16_t x = (Wire.read() << 8) | Wire.read();
  int16_t y = (Wire.read() << 8) | Wire.read();
  int16_t z = (Wire.read() << 8) | Wire.read();
  if (x == 0 && y == 0 && z == 0) return false;   // all zero = sensor asleep/reset/loose wire, never real (gravity!)
  s.ax = x / ACC_LSB_PER_G; s.ay = y / ACC_LSB_PER_G; s.az = z / ACC_LSB_PER_G;
  return true;
}

static bool readImu(Sample &s) {
  if (!readImuRaw(s)) return false;
  s.ax *= gScale; s.ay *= gScale; s.az *= gScale;
  return true;
}

// Keep the board still for ~2 s after power-up. Averages |a| and sets gScale = 1 / mean|a|.
// Skipped when CAL_AUTO is 0 (then gScale = CAL_SCALE from config.h).
static void calibrateScale() {
#if CAL_AUTO
  delay(500);
  double sum = 0; int n = 0;
  for (int i = 0; i < 100; i++) {
    Sample s;
    if (readImuRaw(s)) { sum += sqrt(s.ax*s.ax + s.ay*s.ay + s.az*s.az); n++; }
    delay(20);
  }
  float mean = n ? (float)(sum / n) : 1.0f;
  // sanity: reject if the board was moving / wrong range (keeps default)
  if (mean > 0.8f && mean < 1.25f) gScale = 1.0f / mean;
  Serial.printf("# calibration: mean|a|=%.4f g -> scale=%.4f (%d samples)\n", mean, gScale, n);
#else
  gScale = CAL_SCALE;
#endif
}

static void sendPacket(uint8_t type, float score, float accMag) {
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("[ESP-NOW] SKIP: YoloUNO dang noi WiFi!");
    return;
  }
  FallPacket p = {
    DEVICE_ID, type, score, accMag, millis(),
    (int16_t)heartRateBpm(), (int16_t)heartRateSpo2()
  };
  esp_err_t res = esp_now_send(BROADCAST, (uint8_t*)&p, sizeof(p));
  Serial.printf("[ESP-NOW] TX ch=%d len=%u res=%d\n", WiFi.channel(), (unsigned)sizeof(p), res);
}

void setup() {
  Serial.begin(115200);
  Wire.begin(SDA_PIN, SCL_PIN);
  Wire.setClock(100000);                 // fast I2C: one read ~0.3 ms, leaves room for 50 Hz + Serial
  mpuInit();
  calibrateScale();

#ifndef COLLECT_MODE
  // AP + STA: the AP serves the phone page, ESP-NOW to the hub keeps working on the same channel.
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(AP_SSID, AP_PASS, WIFI_CHANNEL);
  webBegin();
  cloudBegin();                          // home Wi-Fi + CoreIOT in a separate task (settings page: /settings)
  Serial.printf("# Phone page: join Wi-Fi \"%s\" (pass %s), open http://%s\n", AP_SSID, AP_PASS, WiFi.softAPIP().toString().c_str());
#else
  WiFi.mode(WIFI_STA);
  esp_wifi_set_channel(WIFI_CHANNEL, WIFI_SECOND_CHAN_NONE);
#endif
  if (esp_now_init() != ESP_OK) { Serial.println("ESP-NOW init failed"); return; }
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, BROADCAST, 6);
  peer.channel = WIFI_CHANNEL; peer.encrypt = false;
  esp_now_add_peer(&peer);
#ifdef COLLECT_MODE
  Serial.println("ax,ay,az");   // header for ml/collect_data.py
#else
  heartRateBegin();                      // optional MAX30102, shares the MPU6050 I2C bus
#endif
}

void loop() {
  static uint32_t lastSample = 0, lastBeat = 0, lastFall = 0;
#ifndef COLLECT_MODE
  webLoop();                                            // serve the phone page (must run more often than the 20 ms gate)
#endif
  uint32_t now = millis();
  const uint32_t period = 1000 / SAMPLE_RATE_HZ;       // 20 ms
  if (now - lastSample < period) return;
  lastSample += period;                                 // fixed grid: no drift, so the average rate stays 50.0 Hz
  if (now - lastSample > 5 * period) lastSample = now;  // fell far behind (e.g. USB stall): resync

#ifndef COLLECT_MODE
  heartRateUpdate();                                    // poll MAX30102 at the wearable sample rate
#endif

  Sample s;
  static uint8_t failCount = 0;
  if (!readImu(s)) {
    // Loose wire / power glitch can reset the MPU6050 into sleep mode (reads all 0). Re-initialise it.
    if (++failCount >= 5) {
      failCount = 0;
      mpuInit();
      Serial.println("# MPU6050 read failed -> re-initialised (check SDA/SCL/3V3 wires)");
    }
    return;
  }
  failCount = 0;
  float m = sqrtf(s.ax*s.ax + s.ay*s.ay + s.az*s.az);

#ifdef COLLECT_MODE
  Serial.printf("%.4f,%.4f,%.4f\n", s.ax, s.ay, s.az);
  return;
#endif

  // running min/max of |a| over the current 2 s window, printed once per window so you can SEE it is alive
  static float wMin = 99.0f, wMax = 0.0f;
  if (m < wMin) wMin = m;
  if (m > wMax) wMax = m;

  detectorPush(s);
  if (detectorWindowReady()) {
    float score = detectorScore();
    Serial.printf("win: min|a|=%.2fg max|a|=%.2fg score=%.2f\n", wMin, wMax, score);
    webOnWindow(wMin, wMax, score);
    cloudOnWindow(wMin, wMax, score);
    wMin = 99.0f; wMax = 0.0f;
    if (score > 0.8f && now - lastFall > 5000) {   // 5 s cooldown
      lastFall = now;
      Serial.printf("FALL! score=%.2f\n", score);
      webOnFall(now);
      cloudOnFall(score);
      sendPacket(EVT_FALL, score, m);
      // TODO(M1): local feedback - buzzer/LED, maybe a "cancel" button (false alarm)
    }
  }
  if (now - lastBeat > HEARTBEAT_MS) {
    lastBeat = now;
    sendPacket(EVT_HEARTBEAT, 0.0f, m);
  }
}
