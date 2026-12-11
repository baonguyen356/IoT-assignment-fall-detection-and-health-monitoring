# IoT Course Project: Wearable Fall Detection & Health Monitoring

Team of 4. Semester 261, 2026-2027. Platform: **CoreIOT + ESP32-S3 (YoloUNO)**.
Deliverables: PDF report, GitHub repository, demo video.

A wearable node detects falls with an on-device TinyML model and reports them over ESP-NOW to a home hub. The hub also reads a BLE health sensor and forwards all data to CoreIOT, where a dashboard, RuleChain and alert notifications serve caregivers.

## System architecture
```
[Wearable node]  ESP32-S3 + MPU6050 (I2C)                [BLE sensor node]  ESP32-S3
  windowing -> fall detector (TinyML)                       Heart Rate service 0x180D
        |  ESP-NOW (T06)                                         |  BLE notify (T03)
        v                                                        v
                      [Hub node]  ESP32-S3: Wi-Fi + MQTT
                                    |
                                    v
        [CoreIOT]  dashboard (T11) | RuleChain (T12) | alert notification (T13)
                                    ^
                                    |  MQTT direct connection
        [Tasmota node]  ESP32 + I2C temperature/humidity sensor (T01)
```
Connection model: **combined** - direct connection (Tasmota node) and local aggregation through the hub (wearable, BLE sensor).

## Technology element mapping
| Code | Element | Pts | Owner | Location |
|---|---|---|---|---|
| T01 | I2C sensor on Tasmota | 0.5 | M4 | `coreiot/tasmota_setup.md` |
| T03 | Sensor connected via BLE | 1.5 | M3 | `firmware/ble_sensor_node`, `firmware/hub_node/src/ble_client.*` |
| T04 | AI inference on device (TinyML) | 1.0 | M1 | `firmware/wearable_node/src/fall_detector.cpp` |
| T05 | Data collection / training / export tooling | 1.0 | M2 | `ml/` |
| T06 | Wireless communication using ESP-NOW | 1.5 | M1, M3 | `firmware/common/protocol.h`, `wearable_node`, `hub_node` |
| T11 | Dashboard and remote control on CoreIOT | 1.0 | M4 | `coreiot/` |
| T12 | RuleChain smart features | 1.0 | M4 | `coreiot/` |
| T13 | Threshold alert notifications | 0.5 | M4 | `coreiot/` |
| | **Total (cap 8.0)** | **8.0** | | |

Reserve elements: T07 on-device web server, T14 OTA update, N05 mobile app, N02 voice/scream detection. The self-assessment table with evidence is in `docs/SELF_ASSESSMENT.md`.

## Run
```
# Firmware (PlatformIO): mở THƯ MỤC GỐC trong VS Code, chọn env: wearable / wearable_collect / hub / ble_sensor
#   pio run -e wearable -t upload
firmware/hub_node            # copy src/secrets_example.h -> src/secrets.h (Wi-Fi + CoreIOT token)
firmware/wearable_node       # set WIFI_CHANNEL in src/config.h to the hub's Wi-Fi channel
firmware/ble_sensor_node

# Wearable heart-rate measurement (optional MAX30102 module)
# Wire MAX30102 SDA/SCL in parallel with MPU6050: GPIO11/GPIO12; share GND.
# Connect VCC to the supply supported by your MAX30102 breakout (3.3 V is the safe default).
# The sensor is read locally and BPM is printed on the wearable Serial Monitor.
# PlatformIO installs the SparkFun MAX3010x dependency for wearable environments.
# After upload, keep the finger still on the sensor for several seconds and watch for [HR] ... BPM.

# ML pipeline
cd ml && pip install -r requirements.txt
python collect_data.py <PORT> <label>     # requires wearable built with -DCOLLECT_MODE
python train_model.py                     # -> model_data.h (copy to firmware/wearable_node/src/)
```

## Tasks
| Member | Role | Owns |
|---|---|---|
| **M1** | Wearable firmware and on-device AI | `firmware/wearable_node/` |
| **M2** | ML pipeline, measurement and testing | `ml/`, report Section 4 |
| **M3** | Hub and connectivity (ESP-NOW receive, BLE, MQTT) | `firmware/hub_node/`, `firmware/ble_sensor_node/` |
| **M4** | CoreIOT, Tasmota node, integration | `coreiot/`, report merge |
| **Everyone** | Documentation: each writes the report section about their own part | `docs/` |

## Data flow and roadmap
```
wearable: sample 50 Hz -> window (100 samples = 2 s) -> detector      M1
          -> if score > 0.8 : FallPacket over ESP-NOW (+ heartbeat)   M1
hub:      receive (queue) -> JSON telemetry -> MQTT -> CoreIOT        M3
          BLE central <- heart rate notifications -> MQTT             M3
CoreIOT:  telemetry -> RuleChain (fall / heart-rate / offline alarms)
          -> dashboard + notification                                 M4
offline:  collect data -> features -> train -> TFLite int8
          -> model_data.h -> wearable                                 M2 -> M1
```

## Implementation status
| Provided baseline | To be implemented by the team |
|---|---|
| MPU6050 I2C reading, sampling, windowing | TinyML model integrated on the ESP32 (replaces threshold rule) |
| Threshold-based fall rule (free-fall followed by impact) | Feature design, training, tuning, accuracy evaluation |
| ESP-NOW packet format, sender and receiver | Packet-loss handling, wearable-offline detection |
| Wi-Fi + MQTT telemetry publishing | RPC remote commands, reconnect robustness |
| BLE heart-rate server with simulated values | BLE client on the hub, real sensor |
| Serial data logger, training/export skeleton | Dataset, experiments, confusion matrix |
| Documentation templates | Dashboard, RuleChain, alerts, Tasmota publishing, final report |

## Repo tree
```
iot-fall-detection/
├── README.md
├── firmware/
│   ├── common/protocol.h          shared FallPacket (wearable <-> hub)         FROZEN interface
│   ├── wearable_node/             M1  IMU, fall_detector.cpp, ESP-NOW sender, COLLECT_MODE
│   ├── hub_node/                  M3  ESP-NOW receiver, MQTT, ble_client.* (TODO)
│   └── ble_sensor_node/           M3  BLE Heart Rate peripheral (simulated values)
├── ml/                            M2  collect_data.py, train_model.py, requirements.txt
├── coreiot/                       M4  telemetry keys, dashboard/RuleChain TODO list, Tasmota guide
└── docs/                          everyone
    ├── TASKS.md                   assignment, review pairs, schedule
    ├── SELF_ASSESSMENT.md         technology element self-assessment table
    └── REPORT_CHECKLIST.md        report sections and required evidence
```

## Interface contracts
1. **Wearable -> hub:** `FallPacket` in `firmware/common/protocol.h` (device id, event type, fall score, acceleration magnitude, uptime). Changes require the agreement of M1 and M3.
2. **Hub -> CoreIOT telemetry keys:** `device`, `fall` (bool), `fallScore` (0-1), `accMagG`, `heartRate` (bpm). Changes require the agreement of M3 and M4.
3. **ML -> wearable:** `model_data.h` plus the feature extraction in `ml/train_model.py`, re-implemented identically in `fall_detector.cpp`. Window size must be identical: `WINDOW_SIZE` in `config.h` and `WINDOW` in `train_model.py`.
4. Credentials (`secrets.h`) are git-ignored and never committed.

## Design decisions and assumptions
- **ESP-NOW and Wi-Fi share one radio channel.** The wearable is fixed to the hub's (router's) channel via `WIFI_CHANNEL`.
- ESP-NOW callbacks only enqueue packets; MQTT publishing happens in the main loop.
- The threshold rule is a temporary fallback that lets the whole pipeline be tested before the model exists. It is also the baseline against which the TinyML accuracy is compared in Section 4.
- Safety: falls are recorded only onto mattresses/cushions.
- Board = `esp32-s3-devkitc-1` (Yolo:Uno is ESP32-S3); I2C pins SDA=11, SCL=12 in `config.h`.

## Course rules
All reused code and samples (CoreIOT examples, libraries) are cited; the report distinguishes reused and original parts and states the extent of AI-tool usage. Each member can explain their own part at the oral examination.

## Changelog (wearable firmware fix)
- Accelerometer range changed from +-2 g to **+-8 g** (`ACC_FS_SEL`, `ACC_LSB_PER_G` in config.h): falls reach 3-6 g and +-2 g clipped them.
- **Auto scale calibration** at boot (`CAL_AUTO`): keep the board still ~2 s so |a| = 1.00 g at rest (was 1.05 g).
- MPU6050 low-pass filter 44 Hz, I2C 400 kHz, drift-free 50 Hz sampling grid.
- `collect_data.py` prints firmware `#` messages (calibration result). Re-record data after this change; old +-2 g recordings are not compatible.
- Detection mode (`-e wearable`) prints one line per 2 s window: `win: min|a|=.. max|a|=.. score=..`, and `FALL! score=..` on a detected fall.
- Heart rate: feed `checkForBeat` once per new FIFO sample (25 Hz), lower IR LED (0x1F), reset BPM when no beat for 3 s (old code kept showing a stale 70 BPM).
- Wearable `main.cpp` also has the MPU6050 zero-read rejection + auto re-init.
- Phone dashboard (wearable): the board makes Wi-Fi `FallBand` (pass `12345678`, set in config.h). Join it on the phone and open http://192.168.4.1 - shows BPM, min/max |a|, state, fall alarm (vibrate + beep) and fall history.
- SpO2 (blood oxygen) added: red LED on, 100 red/IR samples (4 s) fed to the SparkFun `spo2_algorithm` once per second, last 4 valid results averaged. Reference only, not a medical value.
- Phone page is now fully in English and shows SpO2.
- Settings page (`http://192.168.4.1/settings`): scan/enter home Wi-Fi + CoreIOT server/port/access token (saved in flash). The band then publishes telemetry (`device, fall, fallScore, accMagG, accMin, accMax, fallCount, heartRate, spo2`) to `v1/devices/me/telemetry` every 5 s and immediately on a fall. Runs in its own task, so sampling is not delayed. Needs library `knolleary/PubSubClient` (added to platformio.ini).
- Wi-Fi setup rewritten like the lab `esp32_webserver` project: AP only -> /connect -> AP+STA (10 s timeout) -> page gets the IP -> AP off | failed -> back to AP. BOOT button = setup mode again. Wi-Fi that worked is saved and reconnected at boot. Page style copied from the lab (logo, blue card, teal buttons).
- CoreIOT token: fill `COREIOT_TOKEN` in `firmware/wearable_node/src/coreiot_config.h` (or type it in Settings > CoreIOT). Do not commit a real token.
