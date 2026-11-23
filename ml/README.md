# ML pipeline (M2) - T05 data collection, training and export tooling

```
collect_data.py  -> data/<label>_<subject>_<ts>.csv      (serial, 50 Hz, wearable built with -DCOLLECT_MODE)
train_model.py   -> out/model_data.h + metrics + plots   (features.py defines windows and features)
cpp/fall_features.h + cpp/test_parity.cpp                (C++ twin of features.py + proof that they agree)
stats.py                                                 (mean / median / p95 for latency tables)
```

## 1. Record data (needs the wearable)
1. Uncomment `-DCOLLECT_MODE` in `firmware/wearable_node/platformio.ini`, flash.
2. `pip install -r requirements.txt`
3. `python collect_data.py <PORT> <label> --subject s1 [--seconds 120]`
   Labels (lower-case, no `_`/`-`): `fall walk sit lie stairs jump nearfall` (+ your own). Use the same `--subject` name for the same person.
   The script prints the measured rate - it must be ~50 Hz.
   **Safety: fall onto a mattress/cushions only. Strap the wearable at the SAME place (waist/chest) for every recording.**

Minimum plan for a defensible result (see Report Section 4):
| class | what | amount |
|---|---|---|
| fall | forward / backward / sideways falls onto a mattress | >= 20 falls per subject, >= 3 subjects |
| walk, stairs | normal and fast | >= 2 min per subject |
| sit, lie | sit down/stand up, lie down on bed/sofa | >= 20 transitions per subject |
| jump, nearfall | hard negatives: jumping, stumbling, dropping into a chair | >= 1 min per subject |

## 2. Train
`python train_model.py`.
* Fall recordings: only windows that contain an impact peak (> 2 g) are labelled *fall*; standing before / lying after the fall is dropped (ambiguous). Every other recording = *not fall*.
* **Split by subject** (>= 3 subjects) or by recording file - never by random window, because windows overlap by 75 % and a random split leaks and inflates accuracy.
* Compares 2 feature sets x 3 network sizes with grouped cross-validation on the training part -> `out/experiments.csv`, picks the best F1 (smaller wins ties).
* Final model is evaluated once on the held-out groups, at the **firmware threshold 0.8**, against the existing threshold rule (baseline) -> `out/metrics.json`, `confusion_matrix.png`, `per_activity_fpr.png`.
* Exports a full-int8 TFLite model and `out/model_data.h` (model + normalisation mean/std + quantisation parameters + list of needed TFLite-Micro ops).

## 3. Hand over to M1
Copy `out/model_data.h` and `cpp/fall_features.h` into `firmware/wearable_node/src/`. M1 only has to:
```cpp
float f[kMaxFeatures]; int8_t q[kMaxFeatures];
extractFeatures(win, f);            // win = the Sample[WINDOW_SIZE] buffer, in order
quantizeFeatures(f, q);             // copy q into the TFLite input tensor (int8)
// invoke -> score = dequantizeOutput(output->data.int8[0]);
```
TFLite-Micro op resolver: `AddFullyConnected()` and `AddLogistic()` (the generated header lists the exact ops).

Prove the C++ matches Python (run on the PC, from `ml/`):
```
g++ -std=c++17 -I out -I cpp cpp/test_parity.cpp -o out/test_parity && ./out/test_parity out/parity_vectors.csv
```
Expected: `... -> PASS`. Put that line in the report (evidence for T05/T04).

Notes for M1: `WINDOW_SIZE` (config.h) = `WINDOW` (features.py) = 100 and sampling = 50 Hz. Training windows hop 25 samples; the current firmware evaluates non-overlapping windows, so an impact near a window edge can be split in two - evaluate every 25 samples on a sliding buffer to match training.
