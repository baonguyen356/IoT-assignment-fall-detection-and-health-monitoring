// Hub node: receives ESP-NOW from wearable + BLE from sensor, publishes to CoreIOT (MQTT).
// Covers: T06 (receiver side), T03 (with ble_client), plumbing for T11/T12/T13.
#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include "protocol.h"
#include "secrets.h"      // copy from include_secrets_example.h
#include "ble_client.h"

WiFiClient   net;
PubSubClient mqtt(net);
static QueueHandle_t rxQueue;

// ESP-NOW callback runs in the Wi-Fi task: only copy data here, publish elsewhere.
// (Newer Arduino-ESP32 3.x uses esp_now_recv_info_t* as 1st arg; older 2.x uses const uint8_t* mac.
//  If you get a compile error here, switch the signature - good debugging exercise!)
void onEspNow(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  if (len != sizeof(FallPacket)) return;
  FallPacket p; memcpy(&p, data, sizeof(p));
  xQueueSend(rxQueue, &p, 0);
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
  rxQueue = xQueueCreate(10, sizeof(FallPacket));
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
    JsonDocument doc;                       // ArduinoJson v7
    doc["device"]    = p.deviceId;
    doc["fall"]      = (p.eventType == EVT_FALL);   // dashboard / RuleChain keys off this
    doc["fallScore"] = p.fallScore;
    doc["accMagG"]   = p.accMagG;
    publishTelemetry(doc);
    // TODO(M3): also keep a "last seen" timestamp; no heartbeat for 30 s => "wearable offline" alarm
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
}
