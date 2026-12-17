#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

#define LED_PIN        2
#define WIFI_CHANNEL   1          // Phải trùng WIFI_CHANNEL trong wearable_node/src/config.h
#define LED_DURATION   3000       // Sáng đèn 3 giây rồi tắt

enum EventType : uint8_t {
  EVT_HEARTBEAT = 0,
  EVT_FALL      = 1
};

typedef struct __attribute__((packed)) {
  uint8_t  deviceId;
  uint8_t  eventType;
  float    fallScore;
  float    accMagG;
  uint32_t uptimeMs;
  int16_t  heartRate;
  int16_t  spo2;
} FallPacket;

FallPacket receivedPkt;
volatile bool packetReceived = false;

bool ledIsOn = false;
unsigned long ledStartTime = 0;

void onDataRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  if (len == sizeof(FallPacket)) {
    memcpy(&receivedPkt, data, sizeof(FallPacket));
    packetReceived = true;
  }
}

void setup() {
  Serial.begin(115200);

  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_channel(WIFI_CHANNEL, WIFI_SECOND_CHAN_NONE);

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init failed!");
    return;
  }

  esp_now_register_recv_cb(onDataRecv);
  Serial.println("ESP32 Receiver Ready (waiting for FallPacket)...");
}

void loop() {
  if (packetReceived) {
    packetReceived = false;

    if (receivedPkt.eventType == EVT_FALL) {
      Serial.printf("[FALL!] dev=%u score=%.2f acc=%.2fg HR=%d BPM SpO2=%d%%\n",
                    receivedPkt.deviceId, receivedPkt.fallScore, receivedPkt.accMagG,
                    receivedPkt.heartRate, receivedPkt.spo2);
      digitalWrite(LED_PIN, HIGH);
      ledIsOn = true;
      ledStartTime = millis();
    } else if (receivedPkt.eventType == EVT_HEARTBEAT) {
      Serial.printf("[HEARTBEAT] dev=%u acc=%.2fg HR=%d BPM SpO2=%d%%\n",
                    receivedPkt.deviceId, receivedPkt.accMagG,
                    receivedPkt.heartRate, receivedPkt.spo2);
      // Nếu muốn nhận BẤT KỲ gói tin nào (kể cả heartbeat) cũng sáng LED 3s,
      // thì bỏ comment 3 dòng dưới:
      // digitalWrite(LED_PIN, HIGH);
      // ledIsOn = true;
      // ledStartTime = millis();
    }
  }

  // Tự tắt LED sau đúng 3 giây
  if (ledIsOn && millis() - ledStartTime >= LED_DURATION) {
    digitalWrite(LED_PIN, LOW);
    ledIsOn = false;
    Serial.println("LED OFF");
  }
}