#include "fall_detector.h"
#include "config.h"
#include <Arduino.h>
#include <math.h>

#ifdef USE_TINYML
#include <Chirale_TensorFlowLite.h>
#include "tensorflow/lite/micro/micro_interpreter.h"
#include "tensorflow/lite/micro/micro_mutable_op_resolver.h"
#include "tensorflow/lite/schema/schema_generated.h"
#include "fall_features.h"  // đã include model_data.h

static_assert(kWindowSize == WINDOW_SIZE, "kWindowSize in model_data.h must match WINDOW_SIZE in config.h");
#endif

static constexpr int kHopSize = 25;   // khớp STEP = 25 (0.5 s @ 50 Hz) trong ml/features.py

static Sample gRing[WINDOW_SIZE];
static int    gHead = 0;              // vị trí ghi tiếp theo (cũng là mẫu cũ nhất khi buffer đầy)
static int    gFilled = 0;
static int    gHop = 0;
static bool   gReady = false;

void detectorPush(const Sample &s) {
  gRing[gHead] = s;
  gHead = (gHead + 1) % WINDOW_SIZE;

  if (gFilled < WINDOW_SIZE) {
    gFilled++;
    if (gFilled == WINDOW_SIZE) {
      gReady = true;
      gHop = 0;
    }
  } else if (++gHop >= kHopSize) {
    gHop = 0;
    gReady = true;
  }
}

bool detectorWindowReady() {
  if (!gReady) return false;
  gReady = false;
  return true;
}

// Chép ring buffer ra mảng tuyến tính theo đúng thứ tự thời gian (cũ -> mới)
static void unwrapWindow(Sample out[WINDOW_SIZE]) {
  for (int i = 0; i < WINDOW_SIZE; i++) {
    out[i] = gRing[(gHead + i) % WINDOW_SIZE];
  }
}

static float scoreTinyML(const Sample win[WINDOW_SIZE]) {
#ifndef USE_TINYML
  (void)win;
  return -1.0f;
#else
  static bool initialized = false;
  static bool ready = false;
  constexpr int kArenaSize = 6 * 1024;
  alignas(16) static uint8_t tensorArena[kArenaSize];
  static tflite::MicroInterpreter *interpreter = nullptr;
  static TfLiteTensor *input = nullptr;
  static TfLiteTensor *output = nullptr;

  if (!initialized) {
    initialized = true;
    const tflite::Model *model = tflite::GetModel(g_model);
    if (model->version() != TFLITE_SCHEMA_VERSION) {
      Serial.println("# TinyML: schema version mismatch");
      return -1.0f;
    }

    // Trong int8 TFLite, Dense+ReLU được gộp thành FullyConnected; Sigmoid là Logistic
    static tflite::MicroMutableOpResolver<3> resolver;
    resolver.AddFullyConnected();
    resolver.AddLogistic();
    resolver.AddRelu();

    static tflite::MicroInterpreter staticInterpreter(
        model, resolver, tensorArena, kArenaSize);
    interpreter = &staticInterpreter;

    if (interpreter->AllocateTensors() != kTfLiteOk) {
      Serial.println("# TinyML: AllocateTensors failed");
      return -1.0f;
    }

    input  = interpreter->input(0);
    output = interpreter->output(0);
    if (input->type != kTfLiteInt8 || output->type != kTfLiteInt8) {
      Serial.println("# TinyML: expected int8 input/output tensors");
      return -1.0f;
    }

    ready = true;
    Serial.printf("# TinyML int8 ready (%d features, arena %u / %d bytes)\n",
                  kNumFeatures, (unsigned)interpreter->arena_used_bytes(), kArenaSize);
  }

  if (!ready) return -1.0f;

  float feat[kMaxFeatures];
  extractFeatures(win, feat);
  quantizeFeatures(feat, input->data.int8);

  if (interpreter->Invoke() != kTfLiteOk) {
    Serial.println("# TinyML: Invoke failed");
    return -1.0f;
  }
  return dequantizeOutput(output->data.int8[0]);
#endif
}

static float scoreHeuristic(const Sample win[WINDOW_SIZE]) {
  bool freefall = false;
  for (int i = 0; i < WINDOW_SIZE; i++) {
    const float m = sqrtf(win[i].ax * win[i].ax +
                          win[i].ay * win[i].ay +
                          win[i].az * win[i].az);
    if (m < 0.4f) freefall = true;
    if (freefall && m > 2.5f) return 1.0f;
  }
  return 0.0f;
}

float detectorScore() {
  static Sample win[WINDOW_SIZE];
  unwrapWindow(win);
  const float ml = scoreTinyML(win);
  return (ml >= 0.0f) ? ml : scoreHeuristic(win);
}