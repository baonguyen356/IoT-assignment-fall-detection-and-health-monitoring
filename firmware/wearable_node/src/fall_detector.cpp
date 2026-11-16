#include "fall_detector.h"
#include <math.h>

static Sample win[WINDOW_SIZE];
static int idx = 0;
static bool ready = false;

void detectorPush(const Sample &s) {
  win[idx++] = s;
  if (idx >= WINDOW_SIZE) { idx = 0; ready = true; }
}
bool detectorWindowReady() { bool r = ready; ready = false; return r; }

static float mag(const Sample &s) { return sqrtf(s.ax*s.ax + s.ay*s.ay + s.az*s.az); }

// ---------- Baseline: simple threshold rule ----------
// Fall pattern = free-fall (mag << 1g) followed shortly by an impact (mag >> 1g).
// This works "okay" and lets the team test the whole pipeline BEFORE the AI model exists.
static float scoreHeuristic() {
  bool freefall = false;
  for (int i = 0; i < WINDOW_SIZE; i++) {
    float m = mag(win[i]);
    if (m < 0.4f) freefall = true;
    if (freefall && m > 2.5f) return 1.0f;
  }
  return 0.0f;
}

// ---------- TODO(M1 + M2): TinyML inference (T04) ----------
// 1. M2 trains the model and exports ml/model_data.h (see ml/README).
// 2. M1: add a TFLite-Micro library to platformio.ini
//    (e.g. "tanakamasayuki/TensorFlowLite_ESP32"), include model_data.h,
//    copy the SAME feature extraction used in ml/train_model.py,
//    run the interpreter, return the "fall" probability.
// Return a negative value while it is not implemented.
static float scoreTinyML() {
  return -1.0f;
}

float detectorScore() {
  float s = scoreTinyML();
  if (s >= 0) return s;       // use AI when available
  return scoreHeuristic();    // otherwise fall back to the rule
}
