// Hub node: ESP-NOW receiver + On-device Web Server (T07) + CoreIOT MQTT + Serial Gateway commands (T08)
#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <esp_now.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>

#include <atomic>
#include <cmath>

#include "protocol.h"
#include "secrets.h"
#include "ble_client.h"

#define FALL_LED_PIN 4

static bool     fallLedOn    = false;
static bool     ledAutoOff   = false;
static uint32_t fallLedStart = 0;

WiFiClient   net;
PubSubClient mqtt(net);
WebServer    server(80);

static QueueHandle_t rxQueue;
static uint32_t fallCount = 0;

// Latest telemetry state for On-device Web Server (T07)
static uint8_t lastDeviceId  = 1;
static bool    lastFall      = false;
static float   lastFallScore = 0.0f;
static float   lastAccMagG   = 0.0f;
static int16_t lastHeartRate = -1;
static int16_t lastSpo2      = -1;

static std::atomic<uint32_t> receivedPackets{0};
static std::atomic<uint32_t> invalidPackets{0};
static std::atomic<uint32_t> droppedPackets{0};
static uint32_t lastSeen[256]      = {0};
static bool     wearableOnline[256] = {false};

static const uint32_t OFFLINE_TIMEOUT_MS = 30000;

// ---------- On-device Web UI HTML (T07) ----------
static const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP32 Hub - Local Monitor & Control (T07)</title>
<style>
  body { font-family: Arial, sans-serif; background:#0f172a; color:#f8fafc; margin:0; padding:20px; }
  .wrap { max-width:720px; margin:0 auto; }
  h1 { font-size:22px; margin-bottom:6px; color:#38bdf8; }
  .sub { color:#94a3b8; font-size:13px; margin-bottom:18px; }
  .grid { display:grid; grid-template-columns:repeat(auto-fit,minmax(150px,1fr)); gap:12px; }
  .card { background:#1e293b; border-radius:10px; padding:14px; border:1px solid #334155; }
  .lbl { font-size:12px; color:#94a3b8; text-transform:uppercase; }
  .val { font-size:26px; font-weight:bold; margin-top:6px; }
  .ok { color:#22c55e; } .warn { color:#ef4444; }
  .ctrl { margin-top:18px; display:flex; flex-wrap:wrap; gap:10px; }
  button { padding:10px 16px; border:none; border-radius:8px; font-weight:bold; cursor:pointer; font-size:14px; }
  .b-on { background:#ef4444; color:#fff; }
  .b-off { background:#334155; color:#fff; }
  .b-rst { background:#0284c7; color:#fff; }
</style>
</head>
<body>
<div class="wrap">
  <h1>ESP32 Hub — Local Web Server (T07)</h1>
  <div class="sub">Live ESP-NOW Wearable Telemetry & Local Hardware Control</div>
  <div class="grid">
    <div class="card"><div class="lbl">Wearable</div><div id="online" class="val">--</div></div>
    <div class="card"><div class="lbl">Fall Status</div><div id="fall" class="val">--</div></div>
    <div class="card"><div class="lbl">TinyML Score</div><div id="score" class="val">0.00</div></div>
    <div class="card"><div class="lbl">Accel |a|</div><div id="acc" class="val">0.00 g</div></div>
    <div class="card"><div class="lbl">Heart Rate</div><div id="hr" class="val">-- BPM</div></div>
    <div class="card"><div class="lbl">SpO2</div><div id="spo2" class="val">-- %</div></div>
    <div class="card"><div class="lbl">Fall Count</div><div id="cnt" class="val">0</div></div>
    <div class="card"><div class="lbl">Alert LED (GPIO4)</div><div id="led" class="val">OFF</div></div>
  </div>
  <div class="ctrl">
    <button class="b-on"  onclick="cmd('/api/led?state=1')">Turn Alert LED ON</button>
    <button class="b-off" onclick="cmd('/api/led?state=0')">Turn Alert LED OFF</button>
    <button class="b-rst" onclick="cmd('/api/reset')">Reset Fall Count</button>
  </div>
</div>
<script>
async function refresh() {
  try {
    const r = await fetch('/api/status');
    const d = await r.json();
    const onEl = document.getElementById('online');
    onEl.textContent = d.online ? 'ONLINE' : 'OFFLINE';
    onEl.className = 'val ' + (d.online ? 'ok' : 'warn');
    const fEl = document.getElementById('fall');
    fEl.textContent = d.fall ? 'FALL!' : 'NORMAL';
    fEl.className = 'val ' + (d.fall ? 'warn' : 'ok');
    document.getElementById('score').textContent = Number(d.fallScore).toFixed(2);
    document.getElementById('acc').textContent   = Number(d.accMagG).toFixed(2) + ' g';
    document.getElementById('hr').textContent    = d.heartRate > 0 ? (d.heartRate + ' BPM') : '-- BPM';
    document.getElementById('spo2').textContent  = d.spo2 > 0 ? (d.spo2 + ' %') : '-- %';
    document.getElementById('cnt').textContent   = d.fallCount;
    const lEl = document.getElementById('led');
    lEl.textContent = d.led ? 'ON' : 'OFF';
    lEl.className = 'val ' + (d.led ? 'warn' : 'ok');
  } catch (e) {}
}
async function cmd(url) { await fetch(url); refresh(); }
setInterval(refresh, 1000);
refresh();
</script>
</body>
</html>
)rawliteral";

void setLedState(bool on, bool autoOff = false) {
  digitalWrite(FALL_LED_PIN, on ? HIGH : LOW);
  fallLedOn  = on;
  ledAutoOff = on && autoOff;
  if (on) fallLedStart = millis();
}

void setupWebServer() {
  server.on("/", HTTP_GET, []() {
    server.send_P(200, "text/html", INDEX_HTML);
  });

  server.on("/api/status", HTTP_GET, []() {
    JsonDocument doc;
    doc["device"]    = lastDeviceId;
    doc["online"]    = wearableOnline[lastDeviceId];
    doc["fall"]      = lastFall;
    doc["fallScore"] = lastFallScore;
    doc["accMagG"]   = lastAccMagG;
    doc["heartRate"] = lastHeartRate;
    doc["spo2"]      = lastSpo2;
    doc["fallCount"] = fallCount;
    doc["led"]       = fallLedOn;
    String out;
    serializeJson(doc, out);
    server.send(200, "application/json", out);
  });

  server.on("/api/led", HTTP_GET, []() {
    if (server.hasArg("state")) {
      bool on = (server.arg("state") == "1" || server.arg("state") == "true");
      setLedState(on, false);
      Serial.printf("[WEB] LED set to %s\n", on ? "ON" : "OFF");
    }
    server.send(200, "application/json", fallLedOn ? "{\"led\":true}" : "{\"led\":false}");
  });

  server.on("/api/reset", HTTP_GET, []() {
    fallCount = 0;
    lastFall  = false;
    setLedState(false, false);
    Serial.println("[WEB] Fall count reset");
    server.send(200, "application/json", "{\"fallCount\":0}");
  });

  server.begin();
  Serial.printf("[WEB] On-device Web Server ready: http://%s/\n", WiFi.localIP().toString().c_str());
}

// ---------- ESP-NOW Callback ----------
void onEspNow(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  if (data == nullptr || len != sizeof(FallPacket)) {
    invalidPackets.fetch_add(1, std::memory_order_relaxed);
    return;
  }

  FallPacket p;
  memcpy(&p, data, sizeof(p));

  if (p.deviceId == 0 ||
      (p.eventType != EVT_HEARTBEAT && p.eventType != EVT_FALL) ||
      !std::isfinite(p.fallScore) ||
      p.fallScore < 0.0f || p.fallScore > 1.0f ||
      !std::isfinite(p.accMagG) || p.accMagG < 0.0f) {
    invalidPackets.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  receivedPackets.fetch_add(1, std::memory_order_relaxed);

  if (xQueueSend(rxQueue, &p, 0) != pdTRUE) {
    droppedPackets.fetch_add(1, std::memory_order_relaxed);
  }
}

// ---------- CoreIOT RPC Callback ----------
void onMqtt(char *topic, byte *payload, unsigned int len) {
  Serial.printf("[MQTT] RPC topic=%s payload=%.*s\n", topic, (int)len, (char*)payload);

  JsonDocument request;
  DeserializationError error = deserializeJson(request, payload, len);
  const char* method = request["method"] | "";

  JsonDocument response;
  if (error) {
    response["success"] = false;
    response["error"]   = "Invalid JSON";
  } else if (strcmp(method, "ping") == 0) {
    response["success"] = true;
    response["message"] = "pong";
  } else if (strcmp(method, "setLed") == 0) {
    bool on = request["params"].as<bool>();
    setLedState(on, false);
    response["success"] = true;
    response["led"]     = fallLedOn;
  } else if (strcmp(method, "resetFall") == 0) {
    fallCount = 0;
    lastFall  = false;
    setLedState(false, false);
    response["success"]   = true;
    response["fallCount"] = 0;
  } else {
    response["success"] = false;
    response["error"]   = "Unknown method";
  }

  const char* requestId = strrchr(topic, '/');
  if (requestId == nullptr || *(requestId + 1) == '\0') return;
  requestId++;

  char responseTopic[128];
  snprintf(responseTopic, sizeof(responseTopic), "v1/devices/me/rpc/response/%s", requestId);

  char responsePayload[256];
  size_t n = serializeJson(response, responsePayload, sizeof(responsePayload));
  if (n > 0 && n < sizeof(responsePayload)) {
    mqtt.publish(responseTopic, responsePayload, n);
  }
}

void connectWifi() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  while (WiFi.status() != WL_CONNECTED) { delay(300); Serial.print("."); }
  Serial.printf("\nWiFi OK, IP=%s, channel=%d\n", WiFi.localIP().toString().c_str(), WiFi.channel());
}

void connectMqtt() {
  mqtt.setServer(COREIOT_HOST, COREIOT_PORT);
  mqtt.setCallback(onMqtt);
  if (mqtt.connected()) return;
  if (mqtt.connect("hub-node", COREIOT_TOKEN, "")) {
    mqtt.subscribe("v1/devices/me/rpc/request/+");
    Serial.println("MQTT connected");
  } else {
    Serial.printf("MQTT fail rc=%d\n", mqtt.state());
  }
}

void publishTelemetry(const JsonDocument &doc) {
  char buf[256];
  size_t n = serializeJson(doc, buf, sizeof(buf));
  if (n == 0 || n >= sizeof(buf)) return;

  // Always print JSON to Serial so PC Gateway (T08/N06) can also read it
  Serial.printf("-> %s\n", buf);

  if (mqtt.connected()) {
    mqtt.publish("v1/devices/me/telemetry", buf, n);
  }
}

// ---------- Serial Command Handler (for PC Gateway T08) ----------
void handleSerialCommands() {
  while (Serial.available()) {
    String cmd = Serial.readStringUntil('\n');
    cmd.trim();
    if (cmd == "LED_ON") {
      setLedState(true, false);
      Serial.println("[CMD] LED_ON OK");
    } else if (cmd == "LED_OFF") {
      setLedState(false, false);
      Serial.println("[CMD] LED_OFF OK");
    } else if (cmd == "RESET") {
      fallCount = 0;
      lastFall  = false;
      setLedState(false, false);
      Serial.println("[CMD] RESET OK");
    }
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(FALL_LED_PIN, OUTPUT);
  digitalWrite(FALL_LED_PIN, LOW);

  rxQueue = xQueueCreate(10, sizeof(FallPacket));
  if (rxQueue == nullptr) {
    Serial.println("[ERROR] Failed to create ESP-NOW queue");
    return;
  }

  connectWifi();
  setupWebServer();

  if (esp_now_init() != ESP_OK) Serial.println("ESP-NOW init failed");
  esp_now_register_recv_cb(onEspNow);

  ble_begin();
  connectMqtt();
}

void loop() {
  server.handleClient();
  handleSerialCommands();

  static uint32_t lastMqttAttempt = 0;
  if (!mqtt.connected() && millis() - lastMqttAttempt >= 5000) {
    lastMqttAttempt = millis();
    connectMqtt();
  }
  if (mqtt.connected()) mqtt.loop();

  FallPacket p;
  while (xQueueReceive(rxQueue, &p, 0) == pdTRUE) {
    lastSeen[p.deviceId] = millis();
    if (!wearableOnline[p.deviceId]) {
      wearableOnline[p.deviceId] = true;
      Serial.printf("[ESP-NOW] Wearable %u ONLINE\n", (unsigned)p.deviceId);
    }

    if (p.eventType == EVT_FALL) {
      fallCount++;
      setLedState(true, true);   // Auto-off after 3 seconds
    }

    // Save latest state for Web Server (T07)
    lastDeviceId  = p.deviceId;
    lastFall      = (p.eventType == EVT_FALL);
    lastFallScore = p.fallScore;
    lastAccMagG   = p.accMagG;
    if (p.heartRate > 0) lastHeartRate = p.heartRate;
    if (p.spo2 > 0)      lastSpo2      = p.spo2;

    JsonDocument doc;
    doc["device"]    = p.deviceId;
    doc["fall"]      = lastFall;
    doc["fallScore"] = p.fallScore;
    doc["accMagG"]   = p.accMagG;
    doc["fallCount"] = fallCount;
    if (p.heartRate > 0) doc["heartRate"] = p.heartRate;
    if (p.spo2 > 0)      doc["spo2"]      = p.spo2;
    publishTelemetry(doc);
  }

  static uint32_t lastOfflineCheck = 0;
  if (millis() - lastOfflineCheck >= 1000) {
    lastOfflineCheck = millis();
    for (int id = 1; id < 256; id++) {
      if (wearableOnline[id] && millis() - lastSeen[id] >= OFFLINE_TIMEOUT_MS) {
        wearableOnline[id] = false;
        Serial.printf("[ESP-NOW] Wearable %d OFFLINE\n", id);
        JsonDocument doc;
        doc["device"]  = id;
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
      lastHeartRate = r.heartRate;
      JsonDocument doc;
      doc["heartRate"] = r.heartRate;
      publishTelemetry(doc);
    }
  }

  static uint32_t lastStats = 0;
  if (millis() - lastStats >= 5000) {
    lastStats = millis();
    Serial.printf("[ESP-NOW] Received: %lu | Invalid: %lu | Dropped: %lu | Queue: %u\n",
      (unsigned long)receivedPackets.load(),
      (unsigned long)invalidPackets.load(),
      (unsigned long)droppedPackets.load(),
      (unsigned)uxQueueMessagesWaiting(rxQueue));
  }

  if (fallLedOn && ledAutoOff && millis() - fallLedStart >= 3000) {
    setLedState(false, false);
  }
}