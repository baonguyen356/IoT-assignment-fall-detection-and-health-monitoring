// Hub node: receives ESP-NOW from wearable + BLE from sensor, publishes to CoreIOT (MQTT).
// Covers: T06 (receiver side), T03 (with ble_client), plumbing for T11/T12/T13.
#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>

// Phuc add
#include <atomic>
#include <cmath>

#include "protocol.h"
#include "secrets.h"      // copy from include_secrets_example.h
#include "ble_client.h"

WiFiClient   net;
PubSubClient mqtt(net);
static QueueHandle_t rxQueue;

// Phuc add
// Atomic counters are safe to update in the Wi-Fi callback
// and read from the main loop.
static std::atomic<uint32_t> receivedPackets{0};
static std::atomic<uint32_t> invalidPackets{0};
static std::atomic<uint32_t> droppedPackets{0};
// deviceId is uint8_t, so valid IDs range from 1 to 255.
static uint32_t lastSeen[256] = {0};
static bool wearableOnline[256] = {false};

static const uint32_t OFFLINE_TIMEOUT_MS = 30000;

// ESP-NOW callback runs in the Wi-Fi task: only copy data here, publish elsewhere.
// (Newer Arduino-ESP32 3.x uses esp_now_recv_info_t* as 1st arg; older 2.x uses const uint8_t* mac.
//  If you get a compile error here, switch the signature - good debugging exercise!)
void onEspNow(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  
  // if (len != sizeof(FallPacket)) return; <-- old rejection
  
  // Phuc add
  // reject packets with invalid size/null data
  if (data == nullptr || len != sizeof(FallPacket)) {
    invalidPackets.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  
  FallPacket p; 
  memcpy(&p, data, sizeof(p));

  // Phuc add
  // validate contents in packets
   if (p.deviceId == 0 ||
      (p.eventType != EVT_HEARTBEAT && p.eventType != EVT_FALL) ||
      !std::isfinite(p.fallScore) ||
      p.fallScore < 0.0f || p.fallScore > 1.0f ||
      !std::isfinite(p.accMagG) || p.accMagG < 0.0f) {

    invalidPackets.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  receivedPackets.fetch_add(1, std::memory_order_relaxed);
  
  // Phuc add
  // Count packets dropped when the queue is full.
  if (xQueueSend(rxQueue, &p, 0) != pdTRUE) {
    droppedPackets.fetch_add(1, std::memory_order_relaxed);
  }


  //xQueueSend(rxQueue, &p, 0); <-- đã đem lên trên trong dòng if để check error
}

// CoreIOT -> device commands (RPC). Used for remote control (T11) e.g. "mute buzzer".
void onMqtt(char *topic, byte *payload, unsigned int len) {
  Serial.printf("RPC topic=%s payload=%.*s\n", topic, len, (char*)payload);
  // TODO(M4 + M3): parse method/params with ArduinoJson, act on it,
  // and reply on topic "v1/devices/me/rpc/response/<id>".
}

void connectWifi() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  while (WiFi.status() != WL_CONNECTED) { delay(300); Serial.print("."); }
  Serial.printf("\nWiFi OK, channel=%d  <-- set WIFI_CHANNEL in wearable config to this!\n", WiFi.channel());
}

void connectMqtt() {
  mqtt.setServer(COREIOT_HOST, COREIOT_PORT);
  mqtt.setCallback(onMqtt);
  while (!mqtt.connected()) {
    // ThingsBoard/CoreIOT: username = device access token, empty password
    if (mqtt.connect("hub-node", COREIOT_TOKEN, "")) {
      mqtt.subscribe("v1/devices/me/rpc/request/+");
      Serial.println("MQTT connected");
    } else { Serial.printf("MQTT fail rc=%d\n", mqtt.state()); delay(2000); }
  }
}

void publishTelemetry(const JsonDocument &doc) {
  char buf[256];
  size_t n = serializeJson(doc, buf);
  mqtt.publish("v1/devices/me/telemetry", buf, n);
  Serial.printf("-> %s\n", buf);
}

void setup() {
  Serial.begin(115200);

  // queue can have 10 fall packets
  rxQueue = xQueueCreate(10, sizeof(FallPacket));

  // Phuc add 
  // debug
   if (rxQueue == nullptr) {
    Serial.println("[ERROR] Failed to create ESP-NOW queue");
    return;
  }

  connectWifi();

  if (esp_now_init() != ESP_OK) Serial.println("ESP-NOW init failed");
  esp_now_register_recv_cb(onEspNow);

  ble_begin();
  connectMqtt();
}

void loop() {
  if (!mqtt.connected()) connectMqtt();
  mqtt.loop();

  FallPacket p;
  while (xQueueReceive(rxQueue, &p, 0) == pdTRUE) {

    // Phuc add
    // Both heartbeat and fall packets indicate the device is online.
    lastSeen[p.deviceId] = millis();

    if (!wearableOnline[p.deviceId]) {
      wearableOnline[p.deviceId] = true;

      Serial.printf(
        "[ESP-NOW] Wearable %u ONLINE\n",
        (unsigned)p.deviceId
      );
    }

    JsonDocument doc;                       // ArduinoJson v7
    doc["device"]    = p.deviceId;
    doc["fall"]      = (p.eventType == EVT_FALL);   // dashboard / RuleChain keys off this
    doc["fallScore"] = p.fallScore;
    doc["accMagG"]   = p.accMagG;
    publishTelemetry(doc);
    // TODO(M3): also keep a "last seen" timestamp; no heartbeat for 30 s => "wearable offline" alarm
  }

  // Phuc add
  // wearable offline if no receive heartbeat for 30s
   static uint32_t lastOfflineCheck = 0;

  if (millis() - lastOfflineCheck >= 1000) {
    lastOfflineCheck = millis();

    for (int id = 1; id < 256; id++) {
      if (wearableOnline[id] &&
          millis() - lastSeen[id] >= OFFLINE_TIMEOUT_MS) {

        wearableOnline[id] = false;

        Serial.printf(
          "[ESP-NOW] Wearable %d OFFLINE\n", id
        );

        // Notify CoreIOT that this wearable is offline.
        JsonDocument doc;
        doc["device"] = id;
        doc["offline"] = true;
        publishTelemetry(doc);
      }
    }
  }

  static uint32_t lastBle = 0;
  if (millis() - lastBle > 5000) {
    lastBle = millis();
    BleReading r = ble_poll();
    if (r.valid) {
      JsonDocument doc; doc["heartRate"] = r.heartRate;
      publishTelemetry(doc);
    }
  }

  // Phuc add
  // này làm thêm thôi, print receiver after every 5s, for debug purpose
  static uint32_t lastStats = 0;

  if (millis() - lastStats >= 5000) {
    lastStats = millis();

    Serial.printf(
      "[ESP-NOW] Received: %lu | Invalid: %lu | "
      "Dropped: %lu | Queue: %u\n",
      (unsigned long)receivedPackets.load(),
      (unsigned long)invalidPackets.load(),
      (unsigned long)droppedPackets.load(),
      (unsigned)uxQueueMessagesWaiting(rxQueue)
    );
  }
}
