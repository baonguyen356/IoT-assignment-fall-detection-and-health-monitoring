# Wearable Fall Detection and Health Monitoring

Course project for the Internet of Things(IoT) course, Semester 261 (2026-2027).

- **Repository:** <https://github.com/baonguyen356/IoT-assignment-fall-detection-and-health-monitoring>
- **CoreIOT dashboard:** <https://app.coreiot.io/dashboard/996a18d0-f9da-11f1-a16f-f7ceb5b36005?publicId=e36d6bc0-d366-11f1-9298-f795494fee72>
- **Project report:** Fall Detection and Health Monitoring
- **Instructor:** Dr. Nguyen Hoa Hung

This project combines an ESP32-S3 wearable node, an ESP32 hub, a PC gateway, and CoreIOT. The wearable measures acceleration with an MPU6050, runs an INT8 TinyML classifier, measures heart rate and SpO2 with a MAX30102, and sends telemetry to the hub over ESP-NOW. The hub provides a local web interface and MQTT/USB gateway connectivity. The PC gateway provides event detection and CSV logging, and CoreIOT provides remote monitoring, RuleChains, and alarms.

## Team

| Member | Student ID | Responsibilities |
|---|---:|---|
| Nguyễn Việt | 2353320 | Wearable firmware, MPU6050 sampling/windowing, TinyML integration (T04), ESP-NOW sender (T06) |
| Hoàng Minh Trí | 2413624 | Data collection, ML features, training/export, model evaluation (T05) |
| Lê Trọng Phúc | 2452995 | ESP-NOW receiver, hub firmware, web server (T07), MQTT/RPC (T06) |
| Nguyễn Gia Bảo | 2452128 | PC gateway (T08), custom event dashboard (N06), CoreIOT dashboard, RuleChains, and alarms (T11-T13) |

## System architecture

```text
Wearable node (YoloUNO ESP32-S3)
  MPU6050 (I2C) + MAX30102 (I2C)
  50 Hz sampling -> 100-sample / 2 s window
  INT8 TensorFlow Lite Micro fall classification
                    |
                    | ESP-NOW unicast, 18-byte FallPacket
                    v
Central hub (ESP32)
  ESP-NOW queue -> GPIO 4 alert LED
  HTTP web server on port 80
  Wi-Fi/MQTT to CoreIOT
  JSON telemetry over USB serial
                    |
          +---------+---------+
          |                   |
          v                   v
PC gateway (Python)       CoreIOT
Flask + serial + MQTT     Dashboard + RuleChain + alarms
Events and CSV log
```

The system uses a combined architecture: the hub receives the wearable's ESP-NOW data locally, while the hub and PC gateway publish and synchronize telemetry with CoreIOT.

## Implemented technology elements

The report self-assesses:

| Code | Element | Points | Evidence/location |
|---|---|---:|---|
| T04 | TinyML inference on ESP32-S3 | 1.0 | `firmware/wearable_node/src/fall_detector.cpp`, `model_data.h` |
| T05 | ML data collection, training, evaluation, export | 1.0 | `ml/` |
| T06 | ESP-NOW communication | 1.5 | `firmware/common/protocol.h`, wearable sender, hub receiver |
| T07 | On-device web server | 1.0 | `firmware/hub_node/src/main.cpp` |
| T08 | PC IoT gateway | 1.0 | `gateway_dashboard.py` |
| T11 | CoreIOT dashboard and remote monitoring/control | 1.0 | Public CoreIOT dashboard |
| T12 | CoreIOT RuleChains | 1.0 | CoreIOT platform configuration |
| T13 | Threshold-based alert notifications | 0.5 | CoreIOT alarms |
| N06 | Custom event-recording dashboard | 1.0 | `gateway_dashboard.py`, `events_log.csv` |

The technology score is capped at 8/8; N06 is the implemented advanced feature. OTA (T14), BLE (T03), and Tasmota (T01) are not counted in the report's final technology-element score.

### Report feature identifiers

| Feature | Description |
|---|---|
| F01 | MPU6050 motion monitoring and 50 Hz windowing |
| F02 | ESP-NOW wearable-to-hub fall and heartbeat packets |
| F03 | MAX30102 heart rate and SpO2 monitoring |
| F04 | Central hub ESP-NOW receiver and on-device web server |
| F05 | PC gateway and custom event recorder |
| F06 | CoreIOT remote dashboard |
| F07 | RuleChain and threshold alarms |
| F08 | IMU data collection, training, and TinyML export |

## Repository layout

```text
.
├── README.md
├── platformio.ini
├── gateway_dashboard.py
├── firmware/
│   ├── common/protocol.h
│   ├── wearable_node/
│   ├── hub_node/
│   └── ble_sensor_node/
├── ml/
│   ├── collect_data.py
│   ├── features.py
│   ├── train_model.py
│   ├── out/
│   └── cpp/test_parity.cpp
└── docs/
```

The PC gateway is located at the repository root in the current codebase as `gateway_dashboard.py`. Chapter 6 of the report describes the repository layout conceptually.

## Firmware

### Hardware

- YoloUNO ESP32-S3 wearable node
- MPU6050 accelerometer/gyroscope
- MAX30102 heart-rate and SpO2 sensor
- ESP32 DevKit hub (`esp32dev`) for the sub-project build
- Red LED on hub GPIO 4 with a 220-330 ohm resistor
- Host PC for the Python gateway

### Wearable wiring

| Component | Board connection |
|---|---|
| MPU6050 SDA/SCL | GPIO 11/GPIO 12 |
| MPU6050 address | I2C 0x68 |
| MAX30102 SDA/SCL | GPIO 11/GPIO 12 |
| MAX30102 address | I2C 0x57 |
| I2C clock | 100 kHz |

The wearable currently uses an ±8 g MPU6050 accelerometer range and 44 Hz digital low-pass filter. It performs boot-time scale calibration and samples at 50 Hz.

The submitted report describes the MPU6050 as ±2 g in some text, while the current firmware configures ±8 g. The README and firmware therefore follow the tested source-code configuration. The report also mentions a peak-acceleration gate of 1.8 g; the current `main.cpp` trigger uses `fallScore > 0.8` plus a 5-second cooldown, without a separate peak gate.

### PlatformIO environments

The root `platformio.ini` provides these environments:

| Environment | Purpose |
|---|---|
| `wearable` | TinyML detection, MAX30102, ESP-NOW, Wi-Fi settings, and web UI |
| `wearable_collect` | Serial CSV data collection without detection |
| `hub` | ESP-NOW receiver, MQTT, hub web UI, RPC, and serial gateway |
| `ble_sensor` | Optional simulated BLE Heart Rate peripheral |

Build and upload the wearable environment from the repository root:

```powershell
pio run -e wearable -t upload
pio device monitor -e wearable -b 115200

pio run -e wearable_collect -t upload
```

The hub has a separate PlatformIO configuration:

```powershell
cd firmware\hub_node
pio run -t upload
pio device monitor -b 115200
```

The BLE peripheral is optional:

```powershell
pio run -e ble_sensor -t upload
```

Before uploading the hub, copy the example configuration and provide local values:

```powershell
copy firmware\hub_node\src\secrets_example.h firmware\hub_node\src\secrets.h
```

Never commit real Wi-Fi passwords or CoreIOT access tokens. `firmware/hub_node/src/secrets.h` and wearable credential settings are local configuration.

Set `WIFI_CHANNEL` in `firmware/wearable_node/src/config.h` so it matches the hub/router's Wi-Fi channel. The hub MAC address configured in the wearable firmware must match the hub board.

The hub web server is available at `http://<hub-ip>/` after startup. It exposes:

- `/api/status` - live telemetry
- `/api/led?state=1|0` - turn the GPIO 4 LED on or off
- `/api/reset` - reset the fall count

## ESP-NOW interface

The shared packet is defined in `firmware/common/protocol.h`:

```c
typedef struct __attribute__((packed)) {
  uint8_t  deviceId;
  uint8_t  eventType;
  float    fallScore;
  float    accMagG;
  uint32_t uptimeMs;
  int16_t  heartRate;
  int16_t  spo2;
} FallPacket;
```

The structure is 18 bytes.

- `EVT_HEARTBEAT` is sent every 5 seconds.
- `EVT_FALL` is sent after `fallScore > 0.8`, subject to a 5-second cooldown.
- The hub validates packet size and fields, then places valid packets in a FreeRTOS queue for processing.
- ESP-NOW packet loss in the report's lab run was 0%, with 17 received packets, 0 invalid packets, and 0 dropped packets.

## ML pipeline

Install Python dependencies:

```powershell
cd ml
python -m pip install -r requirements.txt
```

Record labeled data using the `wearable_collect` firmware:

```powershell
pio run -e wearable_collect -t upload
cd ml
python collect_data.py COM7 fall --subject s1 --seconds 120
python collect_data.py COM7 walk --subject s1 --seconds 120
```

Supported labels include `fall`, `walk`, `sit`, `lie`, `stairs`, `jump`, and `nearfall`.

Train and export the model:

```powershell
python train_model.py
```

This produces `out/model_data.h`, `out/model.tflite`, metrics, plots, and parity vectors. Copy the generated `model_data.h` and matching `fall_features.h` into `firmware/wearable_node/src/`, then rebuild the `wearable` environment.

The generated embedded model uses:

- 100-sample windows (2 seconds at 50 Hz)
- 9 extended features
- 16->8->1 hidden/feature network
- full INT8 TensorFlow Lite format
- 3480-byte TFLite model
- 812-byte reported Tensor arena usage
- 6144-byte allocated tensor arena

The held-out subject/test metrics in `ml/out/metrics.json` are:

| System | Accuracy | Precision | Recall | Specificity | F1 |
|---|---:|---:|---:|---:|---:|
| Threshold baseline | 80.74% | 11.85% | 56.61% | 81.78% | 19.60% |
| TinyML float32 | 98.87% | 83.36% | 90.79% | 99.22% | 86.92% |
| **TinyML INT8** | **98.91%** | **84.69%** | **89.91%** | **99.30%** | **87.22%** |

The project uses subject-based splitting, so overlapping windows from the same person do not leak into training and test sets.

## PC IoT gateway

Install the gateway dependencies:

```powershell
python -m pip install flask pyserial paho-mqtt
python gateway_dashboard.py
```

Open `http://localhost:5000`. Update `SERIAL_PORT`, `COREIOT_HOST`, `COREIOT_PORT`, and `COREIOT_TOKEN` in `gateway_dashboard.py` for the local PC and CoreIOT account. Do not commit real credentials.

The hub and gateway communicate over USB serial at 115200 baud. The gateway:

- reads hub JSON telemetry
- detects fall, high/low heart rate, low SpO2, and offline events
- publishes telemetry to CoreIOT
- provides LED and fall-count commands
- sounds a browser alarm for critical events
- writes events to `events_log.csv`

## CoreIOT

The public project dashboard is linked above. Configure a `Fall_detection` CoreIOT device, device profile/template, dashboard, RuleChain, and Alarm rules directly on CoreIOT. Use the device access token in `firmware/hub_node/src/secrets.h` or the wearable Settings page. The repository does not contain CoreIOT platform export files.

Hub telemetry is published as:

```json
{
  "device": 1,
  "fall": false,
  "fallScore": 0,
  "accMagG": 1.00007,
  "heartRate": 88,
  "spo2": 100
}
```

The hub also publishes `fallCount`. The wearable can publish `accMin`, `accMax`, `fallCount`, `heartRate`, and `spo2` directly through its Settings-page MQTT task.

RPC uses `v1/devices/me/rpc/request/+` and `v1/devices/me/rpc/response/<request_id>`. The implemented methods are `ping`, `setLed`, and `resetFall`.

## Run order

1. Start and configure the hub.
2. Note the hub's Wi-Fi channel and ESP-NOW MAC address.
3. Set the channel and peer MAC in the wearable firmware.
4. Build and upload the wearable.
5. Start the PC gateway and close any Serial Monitor using COM8.
6. Open `http://localhost:5000` and `http://<hub-ip>/`.
7. Open the CoreIOT dashboard and verify fall, heart-rate, SpO2, and offline telemetry.

## Measurement summary

- Sensor-to-dashboard latency: mean 206.8 ms, 167-267 ms over 5 trials
- ESP-NOW packet loss: 0% in the report lab test
- Offline timeout: 30 seconds
- INT8 model accuracy: 98.91%
- INT8 model recall: 89.91%
- INT8 model specificity: 99.30%
- INT8 model F1: 87.22%

These values describe the recorded prototype and evaluation. They do not establish clinical accuracy.
