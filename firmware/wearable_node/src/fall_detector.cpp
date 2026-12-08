#include "fall_detector.h"
#include <Arduino.h>
#include <math.h>

#ifdef USE_TINYML
#include <Chirale_TensorFlowLite.h>
#include "tensorflow/lite/micro/all_ops_resolver.h"
#include "tensorflow/lite/micro/micro_interpreter.h"
#include "tensorflow/lite/schema/schema_generated.h"
#include "model_data.h"
#endif

static Sample win[WINDOW_SIZE];
static int idx = 0;
static bool ready = false;

void detectorPush(const Sample &s) {
  win[idx++] = s;
  if (idx >= WINDOW_SIZE) {
    idx = 0;
    ready = true;
  }
}

bool detectorWindowReady() {
  bool r = ready;
  ready = false;
  return r;
}

static float mag(const Sample &s) {
  return sqrtf(s.ax * s.ax + s.ay * s.ay + s.az * s.az);
}

// ---------- Baseline: luật ngưỡng cơ sở ----------
static float scoreHeuristic() {
  bool freefall = false;
  for (int i = 0; i < WINDOW_SIZE; i++) {
    float m = mag(win[i]);
    if (m < 0.4f) freefall = true;
    if (freefall && m > 2.5f) return 1.0f;
  }
  return 0.0f;
}

// ---------- TinyML inference (T04) ----------
#ifdef USE_TINYML
static constexpr int kNumFeatures = 6;
static constexpr int kTensorArenaSize = 8 * 1024;  // 8 KB dư sức cho mạng Dense 16->8->1
alignas(16) static uint8_t tensorArena[kTensorArenaSize];

static tflite::MicroErrorReporter microErrorReporter;
static tflite::AllOpsResolver resolver;
static tflite::MicroInterpreter *interpreter = nullptr;
static TfLiteTensor *inputTensor = nullptr;
static TfLiteTensor *outputTensor = nullptr;
static bool tflmReady = false;

static bool initTinyML() {
  const tflite::Model *model = tflite::GetModel(g_model);
  if (model->version() != TFLITE_SCHEMA_VERSION) {
    Serial.println("[TinyML] Schema version mismatch!");
    return false;
  }

  static tflite::MicroInterpreter staticInterpreter(
      model, resolver, tensorArena, kTensorArenaSize);
  interpreter = &staticInterpreter;

  if (interpreter->AllocateTensors() != kTfLiteOk) {
    Serial.println("[TinyML] AllocateTensors() failed!");
    return false;
  }

  inputTensor = interpreter->input(0);
  outputTensor = interpreter->output(0);
  tflmReady = true;
  Serial.println("[TinyML] Initialized OK.");
  return true;
}

// Trích xuất ĐÚNG 6 đặc trưng giống hàm features(w) trong ml/train_model.py
static void extractFeatures(float out[kNumFeatures]) {
  float m[WINDOW_SIZE];
  float minV = 1e9f, maxV = -1e9f, sum = 0.0f;

  for (int i = 0; i < WINDOW_SIZE; i++) {
    m[i] = mag(win[i]);
    if (m[i] < minV) minV = m[i];
    if (m[i] > maxV) maxV = m[i];
    sum += m[i];
  }
  float meanV = sum / WINDOW_SIZE;

  float varSum = 0.0f;
  float maxDiff = 0.0f;
  for (int i = 0; i < WINDOW_SIZE; i++) {
    float d = m[i] - meanV;
    varSum += d * d;
    if (i > 0) {
      float diff = fabsf(m[i] - m[i - 1]);
      if (diff > maxDiff) maxDiff = diff;
    }
  }
  float stdV = sqrtf(varSum / WINDOW_SIZE);  // NumPy std() mặc định ddof=0
  float ptpV = maxV - minV;                  // np.ptp(mag)

  out[0] = minV;
  out[1] = maxV;
  out[2] = meanV;
  out[3] = stdV;
  out[4] = ptpV;
  out[5] = maxDiff;
}

static float scoreTinyML() {
  if (!tflmReady && !initTinyML()) return -1.0f;

  float feats[kNumFeatures];
  extractFeatures(feats);

  // Nạp input (tự động xử lý cả float32 và int8)
  if (inputTensor->type == kTfLiteFloat32) {
    for (int i = 0; i < kNumFeatures; i++) {
      inputTensor->data.f[i] = feats[i];
    }
  } else if (inputTensor->type == kTfLiteInt8) {
    float scale = inputTensor->params.scale;
    int zp = inputTensor->params.zero_point;
    for (int i = 0; i < kNumFeatures; i++) {
      int32_t q = lroundf(feats[i] / scale) + zp;
      inputTensor->data.int8[i] = (int8_t)constrain(q, -128, 127);
    }
  } else {
    return -1.0f;
  }

  if (interpreter->Invoke() != kTfLiteOk) {
    Serial.println("[TinyML] Invoke failed!");
    return -1.0f;
  }

  // Đọc output xác suất fall [0.0 .. 1.0]
  if (outputTensor->type == kTfLiteFloat32) {
    return outputTensor->data.f[0];
  } else if (outputTensor->type == kTfLiteInt8) {
    return (outputTensor->data.int8[0] - outputTensor->params.zero_point) *
           outputTensor->params.scale;
  }
  return -1.0f;
}
#else
static float scoreTinyML() { return -1.0f; }
#endif

float detectorScore() {
  float s = scoreTinyML();
  if (s >= 0.0f) return s;  // Ưu tiên AI khi đã sẵn sàng
  return scoreHeuristic();  // Fallback về luật ngưỡng
}