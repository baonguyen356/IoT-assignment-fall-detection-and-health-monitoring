#pragma once
// C++ twin of ml/features.py. Copy this file next to model_data.h in firmware/wearable_node/src/.
// Any change here must be mirrored in features.py, then re-run cpp/test_parity.cpp.
// The window has kWindowSize samples (100 = 2 s @ 50 Hz); S is any struct with float ax, ay, az (e.g. Sample).
#include <math.h>
#include <stdint.h>
#include "model_data.h"

constexpr int kFeatTail = 25;       // TAIL in features.py
constexpr int kFeatPosture = 20;    // POSTURE_N in features.py
constexpr int kMaxFeatures = 9;

// Computes the first kNumFeatures features into out[] (order = FEATURE_NAMES in features.py).
template <typename S>
void extractFeatures(const S *w, float *out) {
  float mag[kWindowSize];
  float mn = 1e9f, mx = -1e9f, sum = 0, jerk = 0;
  for (int i = 0; i < kWindowSize; i++) {
    mag[i] = sqrtf(w[i].ax * w[i].ax + w[i].ay * w[i].ay + w[i].az * w[i].az);
    if (mag[i] < mn) mn = mag[i];
    if (mag[i] > mx) mx = mag[i];
    sum += mag[i];
    if (i > 0) { float d = fabsf(mag[i] - mag[i - 1]); if (d > jerk) jerk = d; }
  }
  float mean = sum / kWindowSize;
  float var = 0;
  for (int i = 0; i < kWindowSize; i++) { float d = mag[i] - mean; var += d * d; }
  float f[kMaxFeatures] = {mn, mx, mean, sqrtf(var / kWindowSize), mx - mn, jerk, 0, 0, 0};

  if (kNumFeatures > 6) {
    float tm = 0, tv = 0;
    for (int i = kWindowSize - kFeatTail; i < kWindowSize; i++) tm += mag[i];
    tm /= kFeatTail;
    for (int i = kWindowSize - kFeatTail; i < kWindowSize; i++) { float d = mag[i] - tm; tv += d * d; }
    f[6] = tm; f[7] = sqrtf(tv / kFeatTail);
    float a[3] = {0, 0, 0}, b[3] = {0, 0, 0};
    for (int i = 0; i < kFeatPosture; i++) {
      a[0] += w[i].ax; a[1] += w[i].ay; a[2] += w[i].az;
      const S &e = w[kWindowSize - kFeatPosture + i];
      b[0] += e.ax; b[1] += e.ay; b[2] += e.az;
    }
    for (int k = 0; k < 3; k++) { a[k] /= kFeatPosture; b[k] /= kFeatPosture; }
    float na = sqrtf(a[0]*a[0] + a[1]*a[1] + a[2]*a[2]);
    float nb = sqrtf(b[0]*b[0] + b[1]*b[1] + b[2]*b[2]);
    float den = na * nb;
    f[8] = den > 1e-6f ? 1.0f - (a[0]*b[0] + a[1]*b[1] + a[2]*b[2]) / den : 0.0f;
  }
  for (int i = 0; i < kNumFeatures; i++) out[i] = f[i];
}

// Normalise with the training mean/std and quantise to the int8 model input.
inline void quantizeFeatures(const float *feat, int8_t *q) {
  for (int i = 0; i < kNumFeatures; i++) {
    float v = (feat[i] - kFeatMean[i]) / kFeatStd[i] / kInputScale + kInputZeroPoint;
    long r = lroundf(v);
    q[i] = (int8_t)(r < -128 ? -128 : (r > 127 ? 127 : r));
  }
}

// int8 model output -> probability of "fall" (0..1), the value compared with 0.8 in main.cpp
inline float dequantizeOutput(int8_t q) { return ((int)q - kOutputZeroPoint) * kOutputScale; }
