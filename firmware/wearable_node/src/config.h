#pragma once
#define DEVICE_ID        1
#define SDA_PIN          11
#define SCL_PIN          12
#define SAMPLE_RATE_HZ   50
#define WINDOW_SIZE      100
#define WIFI_CHANNEL     11
#define HEARTBEAT_MS     5000

// --- MPU6050 accelerometer ---
// +-8 g range: a fall impact is 3-6 g. With +-2 g the signal clips and the 2 g / 2.5 g thresholds never fire.
#define ACC_FS_SEL        2         // 0=+-2g, 1=+-4g, 2=+-8g, 3=+-16g
#define ACC_LSB_PER_G     4096.0f   // 16384 / 8192 / 4096 / 2048 for FS_SEL 0..3
// Scale calibration so |a| = 1 g at rest. AUTO measures it at boot (keep the board still ~2 s).
#define CAL_AUTO          1
#define CAL_SCALE         1.0f      // used when CAL_AUTO = 0 (e.g. 0.95 if you always read 1.05 g)

// --- Phone dashboard: the wearable makes its own Wi-Fi. Connect the phone, open http://192.168.4.1 ---
#define AP_SSID           "FallBand"
#define AP_PASS           "12345678"   // at least 8 characters
