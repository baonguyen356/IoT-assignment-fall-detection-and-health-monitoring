#include "heart_rate.h"

#include <Arduino.h>
#include <Wire.h>
#include "MAX30105.h"
#include "heartRate.h"
#include "spo2_algorithm.h"   // keep this include last (it defines a few macros)

namespace {
MAX30105 pulseSensor;

// ---- heart rate (beat detection on the IR signal) ----
constexpr uint8_t  RATE_WINDOW         = 5;
constexpr long     FINGER_IR_THRESHOLD = 30000;   // below this = no finger
constexpr uint8_t  LED_AMPLITUDE_IR    = 0x1F;    // 0x2F gave IR ~197k, close to saturation (262k)
constexpr uint8_t  LED_AMPLITUDE_RED   = 0x1F;    // red LED is needed for SpO2
constexpr uint32_t BEAT_TIMEOUT_MS = 8000;   // no beat for 8 s -> forget the old BPM

float    bpmValues[RATE_WINDOW] = {};
uint8_t  bpmIndex = 0;
uint8_t  bpmCount = 0;
uint32_t lastBeatMs = 0;
uint32_t lastPrintMs = 0;
float    displayedBpm = 0.0f;
long     lastIr = 0;
bool     sensorReady = false;

// ---- SpO2 (red / IR ratio, SparkFun/Maxim algorithm) ----
constexpr int      SPO2_LEN        = 100;         // 4 s of data at 25 samples/s
constexpr int      SPO2_STEP       = 25;          // recompute once per second
constexpr uint8_t  SPO2_AVG        = 4;           // average the last 4 valid results
constexpr uint32_t SPO2_TIMEOUT_MS = 10000;       // no valid result for 10 s -> forget it
#ifdef BUFFER_SIZE
static_assert(SPO2_LEN <= BUFFER_SIZE, "SPO2_LEN is larger than the library's BUFFER_SIZE");
#endif

uint32_t irRing[SPO2_LEN], redRing[SPO2_LEN];
int      ringPos = 0, ringFill = 0, sinceCalc = 0;
float    spo2Values[SPO2_AVG] = {};
uint8_t  spo2Idx = 0, spo2Count = 0;
float    displayedSpo2 = 0.0f;
uint32_t lastSpo2Ms = 0;

void resetBpm() {
  displayedBpm = 0.0f;
  bpmCount = 0;
  bpmIndex = 0;
  lastBeatMs = 0;
}

void resetSpo2() {
  ringPos = ringFill = sinceCalc = 0;
  spo2Idx = spo2Count = 0;
  displayedSpo2 = 0.0f;
}

void computeSpo2(uint32_t now) {
  static uint32_t irBuf[SPO2_LEN], redBuf[SPO2_LEN];
  for (int i = 0; i < SPO2_LEN; i++) {            // oldest sample first
    const int idx = (ringPos + i) % SPO2_LEN;
    irBuf[i] = irRing[idx];
    redBuf[i] = redRing[idx];
  }
  int32_t spo2 = 0, hr = 0;
  int8_t  spo2Valid = 0, hrValid = 0;
  maxim_heart_rate_and_oxygen_saturation(irBuf, SPO2_LEN, redBuf, &spo2, &spo2Valid, &hr, &hrValid);

  if (spo2Valid && spo2 >= 70 && spo2 <= 100) {
    spo2Values[spo2Idx] = (float)spo2;
    spo2Idx = (spo2Idx + 1) % SPO2_AVG;
    if (spo2Count < SPO2_AVG) ++spo2Count;
    float total = 0.0f;
    for (uint8_t i = 0; i < spo2Count; ++i) total += spo2Values[i];
    displayedSpo2 = total / spo2Count;
    lastSpo2Ms = now;
  }
  if (hrValid && hr >= 40 && hr <= 200) {
    bpmValues[bpmIndex] = (float)hr;
    bpmIndex = (bpmIndex + 1) % RATE_WINDOW;
    if (bpmCount < RATE_WINDOW) ++bpmCount;
    float total = 0.0f;
    for (uint8_t i = 0; i < bpmCount; ++i) total += bpmValues[i];
    displayedBpm = total / bpmCount;
    lastBeatMs = now;
  }
}

// Called exactly once per NEW sample from the sensor FIFO (the sensor makes 25 samples/s).
void processSample(long irValue, long redValue, uint32_t now) {
  lastIr = irValue;

  if (irValue < FINGER_IR_THRESHOLD) {
    resetBpm();
    resetSpo2();
    return;
  }

  // SpO2: keep the latest 100 red/IR samples, recompute every second.
  irRing[ringPos] = (uint32_t)irValue;
  redRing[ringPos] = (uint32_t)redValue;
  ringPos = (ringPos + 1) % SPO2_LEN;
  if (ringFill < SPO2_LEN) ++ringFill;
  if (ringFill == SPO2_LEN && ++sinceCalc >= SPO2_STEP) {
    sinceCalc = 0;
    computeSpo2(now);
  }

  // Heart rate: beat detection on IR.
  if (!checkForBeat(irValue)) return;

  if (lastBeatMs != 0) {
    const uint32_t deltaMs = now - lastBeatMs;
    if (deltaMs > 0) {
      const float instantBpm = 60000.0f / deltaMs;
      // Reject implausible intervals, average the latest five valid beats.
      if (instantBpm >= 40.0f && instantBpm <= 200.0f) {
        bpmValues[bpmIndex] = instantBpm;
        bpmIndex = (bpmIndex + 1) % RATE_WINDOW;
        if (bpmCount < RATE_WINDOW) ++bpmCount;
        float total = 0.0f;
        for (uint8_t i = 0; i < bpmCount; ++i) total += bpmValues[i];
        displayedBpm = total / bpmCount;
      }
    }
  }
  lastBeatMs = now;
}
}  // namespace

bool heartRateBegin() {
  // Call after the shared I2C bus has been initialized by the wearable firmware.
  sensorReady = pulseSensor.begin(Wire, I2C_SPEED_STANDARD);
  if (!sensorReady) {
    Serial.println("[HR] MAX30102 not found; check sensor power (3V3), GND, SDA, and SCL.");
    return false;
  }

  // brightness, sample average 4, Red+IR mode, 100 Hz, pulse width 411 us, ADC range 4096
  // -> 100 / 4 = 25 real samples per second (the SpO2 algorithm expects exactly 25).
  pulseSensor.setup(LED_AMPLITUDE_IR, 4, 2, 100, 411, 4096);
  pulseSensor.setPulseAmplitudeRed(LED_AMPLITUDE_RED);
  pulseSensor.setPulseAmplitudeIR(LED_AMPLITUDE_IR);
  pulseSensor.setPulseAmplitudeGreen(0x00);

  Serial.println("[HR] MAX30102 ready. Place a finger gently on the sensor.");
  return true;
}

void heartRateUpdate() {
  if (!sensorReady) return;

  const uint32_t now = millis();

  // Read only NEW samples from the sensor FIFO.
  pulseSensor.check();
  while (pulseSensor.available()) {
    processSample((long)pulseSensor.getFIFOIR(), (long)pulseSensor.getFIFORed(), now);
    pulseSensor.nextSample();
  }

  // Do not keep showing old values when the signal is lost.
  if (lastBeatMs != 0 && now - lastBeatMs > BEAT_TIMEOUT_MS) resetBpm();
  if (displayedSpo2 > 0.0f && now - lastSpo2Ms > SPO2_TIMEOUT_MS) displayedSpo2 = 0.0f;

  if (now - lastPrintMs >= 1000) {
    lastPrintMs = now;
    if (lastIr < FINGER_IR_THRESHOLD) {
      Serial.printf("[HR] -- BPM | finger not detected | IR=%ld\n", lastIr);
    } else {
      char hrTxt[16], o2Txt[16];
      if (displayedBpm > 0.0f) snprintf(hrTxt, sizeof(hrTxt), "%.0f BPM", displayedBpm);
      else                     snprintf(hrTxt, sizeof(hrTxt), "-- BPM");
      if (displayedSpo2 > 0.0f) snprintf(o2Txt, sizeof(o2Txt), "SpO2 %.0f%%", displayedSpo2);
      else                      snprintf(o2Txt, sizeof(o2Txt), "SpO2 --");
      Serial.printf("[HR] %s | %s | IR=%ld\n", hrTxt, o2Txt, lastIr);
    }
  }
}

bool heartRateReady()  { return sensorReady; }
int  heartRateBpm()    { return displayedBpm > 0.0f ? (int)(displayedBpm + 0.5f) : 0; }
int  heartRateSpo2()   { return displayedSpo2 > 0.0f ? (int)(displayedSpo2 + 0.5f) : 0; }
bool heartRateFinger() { return sensorReady && lastIr >= FINGER_IR_THRESHOLD; }
long heartRateIr()     { return lastIr; }
