# Report Section 4 - Measurement and Testing (M2 draft)

> **How to use this draft.** Structure, protocols and tables are ready. Every `TODO` is a number or screenshot that must come
> from a real run - do not invent values.
> Where a test could not be done, say so in 4.6 (Limitations); the lecturer grades partial work by completion level.
> Keep raw logs / photos / screenshots in `docs/evidence/` and name them as in the "Evidence" column.

## 4.1 Goals and what is measured

| # | Question | Element | Metric | Target (our own acceptance criterion) |
|---|---|---|---|---|
| G1 | Does the TinyML model detect falls better than the threshold rule? | T04, T05 | recall, specificity, F1 on unseen subjects | recall >= 90 %, specificity >= 95 % |
| G2 | Does the quantised model on the ESP32 behave like the one trained on the PC? | T04, T05 | int8 vs float32 metrics; C++ vs Python feature parity | F1 drop <= 2 points; parity PASS |
| G3 | Is inference cheap enough for the wearable? | T04 | model size, inference time, RAM | < 20 ms per window, tensor arena < 20 kB |
| G4 | How reliable is the wearable -> hub link? | T06 | packet loss vs distance / obstacles | loss < 2 % at 5 m indoors |
| G5 | How long from a fall to the alert on the caregiver's phone? | T06, T11-T13 | end-to-end latency | median < 5 s |
| G6 | Does the system notice failures? | T12, T13 | detection time of wearable offline, hub reconnect | offline alarm within 2 x heartbeat + margin |
| G7 | Do the sensors report plausible values? | T01, T03 | BLE heart-rate vs reference, Tasmota temperature vs reference | within sensor tolerance |

Targets are our own design goals, chosen before measuring; state in 4.5 whether each was met.

## 4.2 Test setup

| Item | Value (fill in) |
|---|---|
| Hardware | ESP32-S3 YoloUNO x TODO, MPU6050 (+-2 g, 50 Hz), BLE sensor node, Tasmota node + TODO sensor |
| Wearable position | TODO (waist / chest), fixed strap, same orientation for all subjects |
| Firmware versions | git commit hashes of `wearable_node`, `hub_node`, `ble_sensor_node` |
| Network | Wi-Fi router TODO, channel TODO (ESP-NOW uses the same channel), CoreIOT server TODO |
| Subjects | TODO subjects (code names s1..sN), age/height/weight ranges; consent given; team members only |
| Safety | all falls onto a mattress / thick cushions, spotter present, no falls by subjects with injuries |
| Tools | `ml/collect_data.py`, `ml/train_model.py`, `ml/stats.py`, phone video @ 60 fps for timing, TODO |

## 4.3 ML evaluation (G1-G3)

### 4.3.1 Dataset
Table generated from `ml/data/` (counts per label and per subject; `train_model.py` prints files, windows, fall events).

| Label | Description | Files | Minutes | Windows | Subjects |
|---|---|---|---|---|---|
| fall | forward / backward / sideways onto mattress | TODO | TODO | TODO | TODO |
| walk, stairs | normal / fast walking, stairs | TODO | TODO | TODO | TODO |
| sit, lie | sitting down, standing up, lying down | TODO | TODO | TODO | TODO |
| jump, nearfall | hard negatives: jumping, stumbling, dropping into a chair | TODO | TODO | TODO | TODO |

Total: TODO fall events, TODO windows (TODO fall / TODO not fall).

### 4.3.2 Method
* **Windows:** 100 samples (2 s) at 50 Hz, hop 25 samples (0.5 s), identical to the firmware window.
* **Labels:** in `fall` recordings a window is *fall* only if it contains an impact peak (> 2 g, at least 0.2 s from the window edge); the standing / lying parts before and after the fall are dropped. All other recordings are *not fall*.
* **Features** (`ml/features.py`, re-implemented in `ml/cpp/fall_features.h`): magnitude min, max, mean, std, peak-to-peak, max jerk (basic, 6); plus mean and std of the last 0.5 s and a posture-change measure between the start and end of the window (extended, 9).
* **Model:** small fully-connected network (input -> hidden layers -> sigmoid), trained with class weights, z-score normalisation using training statistics, converted to full-int8 TFLite.
* **Split:** by **subject** (TODO: held-out subjects = ...). Windows overlap by 75 %, so a random split would leak and overstate accuracy; we therefore never split randomly. Model selection uses grouped cross-validation on the training subjects only; the held-out subjects are used once.
* **Operating point:** score threshold 0.8, the value used by `wearable_node/src/main.cpp`.
* **Baseline:** the original rule (free-fall < 0.4 g followed by impact > 2.5 g) evaluated on the same windows.
* Reproduce: `cd ml && python train_model.py` -> `out/experiments.csv`, `out/metrics.json`.

### 4.3.3 Experiments (model selection)
Paste `out/experiments.csv`:

| Features | Hidden | Params | CV F1 (mean +- std) | CV recall | CV specificity |
|---|---|---|---|---|---|
| basic (6) | 8 | TODO | TODO | TODO | TODO |
| basic (6) | 16-8 | TODO | TODO | TODO | TODO |
| basic (6) | 32-16 | TODO | TODO | TODO | TODO |
| extended (9) | 8 | TODO | TODO | TODO | TODO |
| extended (9) | 16-8 | TODO | TODO | TODO | TODO |
| extended (9) | 32-16 | TODO | TODO | TODO | TODO |

Chosen configuration: TODO, because TODO (accuracy vs size; mention if two configurations are within one std).

### 4.3.4 Results on held-out subjects

| System | Precision | Recall | Specificity | F1 | AUC | TP / FP / FN / TN |
|---|---|---|---|---|---|---|
| Threshold rule (baseline) | TODO | TODO | TODO | TODO | TODO | TODO |
| TinyML float32 | TODO | TODO | TODO | TODO | TODO | TODO |
| **TinyML int8 (deployed)** | TODO | TODO | TODO | TODO | TODO | TODO |

* Figure 4.1: `ml/out/confusion_matrix.png` (int8 model).
* Figure 4.2: `ml/out/per_activity_fpr.png` - false-alarm rate per activity, rule vs model. Discuss which activities fool each detector (typically jumping and dropping into a chair).
* Window-level numbers count 4 overlapping windows per fall; also report **event-level** results from the live trials in 4.4 (ST-7), which is what a caregiver experiences.

### 4.3.5 Deployment checks (G2, G3)
| Check | Result | Evidence |
|---|---|---|
| C++ vs Python feature parity (`cpp/test_parity.cpp`) | TODO PASS/FAIL, max rel. error TODO | terminal screenshot `ev_parity.png` |
| int8 vs float32 F1 | TODO vs TODO | `metrics.json` |
| Model size (flash) | TODO bytes (`g_model_len`) | `model_data.h` |
| Tensor arena actually needed | TODO bytes (`interpreter.arena_used_bytes()`) | serial log |
| Feature extraction time on ESP32 | TODO us (mean of 100 windows, `micros()`) | serial log `ev_timing.txt` |
| Invoke time on ESP32 | TODO us | serial log |
| Same input -> same score on ESP32 and PC | TODO (compare 10 windows) | table |

## 4.4 System tests (G4-G7)
For every test: repeat the stated number of times, keep the raw log, summarise with `python ml/stats.py <file>`.

### ST-1 ESP-NOW link reliability (G4, T06)
* **Procedure:** wearable sends the 5 s heartbeat with an incrementing counter (or use `uptimeMs` gaps); hub logs received packets for 10 min per position. Compare received vs expected.
* **Conditions:** 1 m, 5 m, 10 m line of sight; 5 m through one wall; with the phone / router busy (TODO).
* **Result table:** distance / obstacle | expected packets | received | loss % | RSSI (if logged).

### ST-2 Fall alarm latency (G5, T06 + T11-T13)
* **Procedure:** film the wearable and the phone / dashboard together at 60 fps. t0 = frame of the impact, t1 = LED/serial "FALL!" on the wearable (if available), t2 = telemetry visible on the CoreIOT dashboard, t3 = notification on the phone. Frame counting gives +-17 ms; no clock synchronisation needed.
* **Repetitions:** >= 10 falls. Report median, p95, max of t3 - t0 and the per-stage split (detection / ESP-NOW + MQTT / RuleChain + notification).
* **Result:** `stats.py` line for each stage.

### ST-3 Live fall detection trials (G1, event level)
* **Procedure:** final firmware, fresh subject(s) not in the training set; each performs the fall types below onto the mattress. Count alarms on the dashboard.
* **Table:** fall type | trials | detected | missed | detection rate. Types: forward, backward, left, right, slump to knees (TODO choose; >= 10 each).

### ST-4 False alarms during daily activities (G1)
* **Procedure:** wear the device for TODO min of scripted activities (walking, sitting down hard, stairs, jumping, bending to pick up an object, quickly lying on a bed) plus TODO hours of normal wear. Count alarms.
* **Table:** activity | duration | false alarms. Report alarms per hour of wear.

### ST-5 Wearable offline and recovery (G6, T12)
* **Procedure:** switch the wearable off, measure time until the offline alarm / notification (>= 5 times); switch it on again, measure time until the status returns to normal. Same for hub Wi-Fi drop (disconnect router 30 s) - are the readings resumed and does MQTT reconnect automatically?
* **Table:** event | repetitions | detection time (median, max) | recovered automatically (Y/N).

### ST-6 BLE heart-rate sensor (G7, T03)
* **Procedure:** if a real sensor is used, compare with a reference (pulse oximeter / smartwatch) over TODO readings at rest and after exercise; otherwise state that values are simulated. Also test BLE disconnect / auto-reconnect time (>= 5 times) and the range at which notifications stop.
* **Table:** condition | reference bpm | node bpm | abs. error. Mean absolute error: TODO.

### ST-7 Tasmota I2C sensor (G7, T01)
* **Procedure:** compare temperature / humidity with a reference thermometer / hygrometer at TODO points; check update period on CoreIOT.
* **Table:** reference | Tasmota | error. Screenshot of the dashboard.

### ST-8 Threshold alerts (T13)
* **Procedure:** push heart-rate above / below the rule limits (e.g. by changing the simulated value); verify that exactly one notification is sent and note the delay (>= 5 times). Check there is no alert storm.

## 4.5 Evaluation
Fill after the tests; reuse this skeleton:
* **Goals met / not met:** table G1-G7 with the measured value next to the target (Section 4.1).
* **TinyML vs rule:** by how much did recall / false-alarm rate change, and why (which features helped; per-activity chart).
* **Weak points found:** e.g. which fall types are missed, which ADL cause false alarms, link loss at long range.
* **Threats to validity:** few subjects (all students, young), mattress falls differ from real falls, sensor position fixed, one device, small dataset - results will not transfer to elderly people without new data.

## 4.6 Limitations of the testing
List honestly what was not tested (e.g. real elderly users, long-term battery life, many wearables at once, CoreIOT outage) and what was simulated (e.g. BLE heart rate).

## 4.7 Use of AI tools (required by the course rules)
State which parts of the ML pipeline and this section were written with AI assistance (e.g. initial structure of `train_model.py`, test-plan draft), and that the data collection, experiments, measurements and conclusions were done by the team. M2 must be able to explain the windowing, the leakage issue, the features and the quantisation at the oral exam.

## Evidence checklist for this section
- [ ] `ml/out/experiments.csv`, `metrics.json`, `confusion_matrix.png`, `per_activity_fpr.png` (real data)
- [ ] screenshot of `test_parity` PASS
- [ ] raw data folder description (subjects, counts) - not necessarily committed (privacy), but counts in 4.3.1
- [ ] ESP32 timing log, arena size
- [ ] ST-1..ST-8 raw logs / videos, link to the demo video timestamps
- [ ] git commits from M2 visible (collect_data, train_model, features, cpp, docs)

## Candidate references (M2 part of Section 1; verify every detail in the original source before citing)
1. Igual, R., Medrano, C., Plaza, I. "Challenges, issues and trends in fall detection systems", BioMedical Engineering OnLine 12:66, 2013.
2. Ozdemir, A. T., Barshan, B. "Detecting falls with wearable sensors using machine learning techniques", Sensors 14(6), 2014.
3. Sucerquia, A., Lopez, J. D., Vargas-Bonilla, J. F. "SisFall: A fall and movement dataset", Sensors 17(1):198, 2017.
4. Warden, P., Situnayake, D. "TinyML: Machine Learning with TensorFlow Lite on Arduino and Ultra-Low-Power Microcontrollers", O'Reilly, 2019.
5. David, R. et al. "TensorFlow Lite Micro: Embedded machine learning for TinyML systems", MLSys 2021.
6. Jacob, B. et al. "Quantization and training of neural networks for efficient integer-arithmetic-only inference", CVPR 2018.
