#include "cloud.h"

#include <WiFi.h>
#include <PubSubClient.h>
#include <Preferences.h>
#include "config.h"
#include "coreiot_config.h"
#include "heart_rate.h"

#define BOOT_PIN 0
#define CONNECT_TIMEOUT_MS 10000UL
#define AP_GRACE_MS  30000UL     // keep the AP at most this long after connecting (if the page stops asking)
#define AP_LINGER_MS 1500UL      // extra time after the page got the IP, so the reply reaches the phone
#define RETRY_MS     30000UL     // saved Wi-Fi not reachable at boot: try again every 30 s

static Preferences       prefs;
static SemaphoreHandle_t mtx;
static WiFiClient        netClient;
static PubSubClient      mqtt(netClient);

// Settings (RAM copy). Handler writes under mtx, the cloud task reads under mtx.
static String   gSsid, gPass, gHost, gToken;
static uint16_t gPort = COREIOT_PORT;
static volatile bool gSaveCoreiot = false;

static volatile CloudConn gState = CLOUD_IDLE;
static volatile bool      gConnectRequested = false;
static volatile bool      gDelivered = false;
static volatile uint32_t  gDeliveredMs = 0;
static volatile bool      gAutoConnect = false;     // connecting with saved credentials at boot (keep the AP)
static volatile bool      gApUp = true;
static volatile bool      gMqttUp = false;

// Latest values from the sampling loop.
static volatile float    gMin = 1.0f, gMax = 1.0f, gScore = 0.0f;
static volatile bool     gFallPending = false;
static volatile float    gFallScore = 0.0f;
static volatile uint32_t gFallCount = 0;

static void loadCfg() {
  prefs.begin("cfg", true);
  gSsid  = prefs.getString("ssid", "");
  gPass  = prefs.getString("pass", "");
  gHost  = prefs.getString("host", COREIOT_HOST);
  gPort  = prefs.getUShort("port", COREIOT_PORT);
  gToken = prefs.getString("token", COREIOT_TOKEN);
  prefs.end();
  if (gHost.length() == 0) gHost = COREIOT_HOST;
  if (gPort == 0) gPort = COREIOT_PORT;
}

static void startAP() {
  WiFi.disconnect();
  WiFi.mode(WIFI_AP);
  if (!WiFi.softAP(AP_SSID, AP_PASS, WIFI_CHANNEL)) Serial.println("# softAP failed (password must be >= 8 chars)");
  gApUp = true;
}

static void beginStation(const String &ssid, const String &pass) {
  WiFi.mode(WIFI_AP_STA);                         // AP keeps running while we try
  if (pass.isEmpty()) WiFi.begin(ssid.c_str());
  else                WiFi.begin(ssid.c_str(), pass.c_str());
  Serial.printf("# Connecting to Wi-Fi: %s\n", ssid.c_str());   // never print the password
}

static void dropApKeepSta() {
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  gApUp = false;
  Serial.println("# AP off, station only. Open the band page at the IP shown in the Settings page.");
}

static void publishTelemetry(bool fall, float score) {
  const float mn = gMin, mx = gMax;
  const int bpm = heartRateBpm(), spo2 = heartRateSpo2();
  char buf[320];
  int n = snprintf(buf, sizeof(buf),
    "{\"device\":%d,\"fall\":%s,\"fallScore\":%.2f,\"accMagG\":%.2f,\"accMin\":%.2f,\"accMax\":%.2f,\"fallCount\":%lu",
    DEVICE_ID, fall ? "true" : "false", score, mx, mn, mx, (unsigned long)gFallCount);
  if (bpm > 0)  n += snprintf(buf + n, sizeof(buf) - n, ",\"heartRate\":%d", bpm);
  if (spo2 > 0) n += snprintf(buf + n, sizeof(buf) - n, ",\"spo2\":%d", spo2);
  snprintf(buf + n, sizeof(buf) - n, "}");
  bool ok = mqtt.publish(TELEMETRY_TOPIC, buf);
  Serial.printf("# MQTT publish %s: %s\n", ok ? "OK" : "FAIL", buf);
}

static void cloudTask(void *) {
  pinMode(BOOT_PIN, INPUT_PULLUP);
  String   ssid, pass, host, token;
  uint16_t port = COREIOT_PORT;
  uint32_t connectStart = 0, connectedMs = 0, retryAt = 0;
  uint32_t nextMqtt = 0, backoff = MQTT_BACKOFF_MIN_MS, lastPub = 0;
  bool     savedWifi = false;
  char     clientId[24];
  snprintf(clientId, sizeof(clientId), "fallband-%d", DEVICE_ID);

  xSemaphoreTake(mtx, portMAX_DELAY);
  loadCfg();
  ssid = gSsid; pass = gPass; host = gHost; port = gPort; token = gToken;
  xSemaphoreGive(mtx);
  mqtt.setSocketTimeout(5);
  mqtt.setKeepAlive(30);
  mqtt.setBufferSize(384);

  if (ssid.length()) {                            // saved Wi-Fi: reconnect automatically at boot, AP stays on
    gAutoConnect = true;
    gState = CLOUD_CONNECTING;
    connectStart = millis();
    beginStation(ssid, pass);
  }

  for (;;) {
    // BOOT button: back to setup mode (AP only), like the lab project
    if (digitalRead(BOOT_PIN) == LOW) {
      vTaskDelay(pdMS_TO_TICKS(30));
      if (digitalRead(BOOT_PIN) == LOW && WiFi.getMode() != WIFI_AP) {
        if (mqtt.connected()) mqtt.disconnect();
        gMqttUp = false;
        startAP();
        gState = CLOUD_IDLE;
        gAutoConnect = false;
        Serial.println("# BOOT pressed: setup mode (AP only)");
        while (digitalRead(BOOT_PIN) == LOW) vTaskDelay(pdMS_TO_TICKS(20));
      }
    }

    // New connect request from the Settings page
    if (gConnectRequested) {
      gConnectRequested = false;
      xSemaphoreTake(mtx, portMAX_DELAY);
      ssid = gSsid; pass = gPass; host = gHost; port = gPort; token = gToken;
      const bool saveCfg = gSaveCoreiot; gSaveCoreiot = false;
      xSemaphoreGive(mtx);
      if (saveCfg) {
        prefs.begin("cfg", false);
        prefs.putString("host", host);
        prefs.putUShort("port", port);
        prefs.putString("token", token);
        prefs.end();
      }
      if (mqtt.connected()) mqtt.disconnect();
      gMqttUp = false;
      gAutoConnect = false;
      savedWifi = false;
      gDelivered = false;
      gState = CLOUD_CONNECTING;
      connectStart = millis();
      beginStation(ssid, pass);
    }

    if (gState == CLOUD_CONNECTING) {
      if (WiFi.status() == WL_CONNECTED) {
        Serial.printf("# Wi-Fi connected, IP %s\n", WiFi.localIP().toString().c_str());
        connectedMs = millis();
        gState = CLOUD_CONNECTED;
        backoff = MQTT_BACKOFF_MIN_MS;
        nextMqtt = 0;
        if (!savedWifi) {                         // remember a Wi-Fi that really worked
          prefs.begin("cfg", false);
          prefs.putString("ssid", ssid);
          prefs.putString("pass", pass);
          prefs.end();
          savedWifi = true;
        }
      } else if (millis() - connectStart > CONNECT_TIMEOUT_MS) {
        Serial.println("# Wi-Fi connect failed.");
        if (gAutoConnect) {                       // saved Wi-Fi not in range: keep AP, retry later
          gState = CLOUD_FAILED;
          retryAt = millis() + RETRY_MS;
        } else {                                  // typed in the page: back to setup mode
          startAP();
          gState = CLOUD_FAILED;
        }
      }
    } else if (gState == CLOUD_FAILED) {
      if (gAutoConnect && millis() >= retryAt && ssid.length()) {
        gState = CLOUD_CONNECTING;
        connectStart = millis();
        beginStation(ssid, pass);
      }
    } else if (gState == CLOUD_CONNECTED) {
      // Switch the AP off once the page has the IP (or after a grace time). Not for boot auto-connect.
      if (gApUp && !gAutoConnect) {
        const bool deliveredOk = gDelivered && (millis() - gDeliveredMs > AP_LINGER_MS);
        const bool expired = (millis() - connectedMs > AP_GRACE_MS);
        if (deliveredOk || expired) dropApKeepSta();
      }

      if (WiFi.status() != WL_CONNECTED) {
        gMqttUp = false;                          // auto-reconnect is on; just wait
      } else if (token.length() == 0) {
        gMqttUp = false;                          // no CoreIOT token configured
      } else if (!mqtt.connected()) {
        gMqttUp = false;
        if ((int32_t)(millis() - nextMqtt) >= 0) {
          mqtt.setServer(host.c_str(), port);
          Serial.printf("# MQTT connecting to %s:%u ...\n", host.c_str(), port);
          if (mqtt.connect(clientId, token.c_str(), "")) {        // user name = access token
            Serial.println("# MQTT connected");
            gMqttUp = true;
            backoff = MQTT_BACKOFF_MIN_MS;
            lastPub = 0;
          } else {
            Serial.printf("# MQTT failed rc=%d (5 = wrong token), retry in %lu ms\n", mqtt.state(), (unsigned long)backoff);
            nextMqtt = millis() + backoff;
            backoff = backoff * 2;
            if (backoff > MQTT_BACKOFF_MAX_MS) backoff = MQTT_BACKOFF_MAX_MS;
          }
        }
      } else {
        gMqttUp = true;
        mqtt.loop();
        if (gFallPending) {
          gFallPending = false;
          publishTelemetry(true, gFallScore);
          lastPub = millis();
        } else if (lastPub == 0 || millis() - lastPub >= PUBLISH_PERIOD_MS) {
          lastPub = millis() ? millis() : 1;
          publishTelemetry(false, gScore);
        }
      }
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

void cloudBegin() {
  mtx = xSemaphoreCreateMutex();
  xTaskCreatePinnedToCore(cloudTask, "cloud", 8192, nullptr, 1, nullptr, 0);
}

void cloudOnWindow(float minG, float maxG, float score) { gMin = minG; gMax = maxG; gScore = score; }

void cloudOnFall(float score) {
  gFallScore = score;
  gFallCount = gFallCount + 1;
  gFallPending = true;
}

CloudStatus cloudStatus() {
  CloudStatus s;
  s.state  = gState;
  s.wifiUp = WiFi.status() == WL_CONNECTED;
  s.mqttUp = gMqttUp;
  s.rssi   = s.wifiUp ? WiFi.RSSI() : 0;
  s.ssid   = s.wifiUp ? WiFi.SSID() : String("");
  s.ip     = s.wifiUp ? WiFi.localIP().toString() : String("");
  s.apUp   = gApUp;
  return s;
}

void cloudRequestConnect(const String &ssid, const String &pass, const String &host, uint16_t port, const String &token) {
  xSemaphoreTake(mtx, portMAX_DELAY);
  gSsid = ssid;
  gPass = pass;
  if (host.length())  gHost = host;
  if (port)           gPort = port;
  if (token.length()) gToken = token;
  gSaveCoreiot = true;
  xSemaphoreGive(mtx);
  gState = CLOUD_CONNECTING;                      // /status answers "connecting" from the first poll
  gDelivered = false;
  gConnectRequested = true;
}

void cloudMarkDelivered() {
  if (!gDelivered) { gDelivered = true; gDeliveredMs = millis(); }
}
