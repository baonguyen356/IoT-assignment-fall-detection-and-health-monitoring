// BLE peripheral: exposes a Heart Rate service (0x180D / 0x2A37) - T03.
// Baseline sends a FAKE heart rate so the hub developer can work in parallel.
#include <Arduino.h>
#include <NimBLEDevice.h>

NimBLECharacteristic *hrChar;

// Phuc add
// Restart advertising when the hub disconnects.
class HeartRateServerCallbacks : public NimBLEServerCallbacks {

  void onDisconnect(NimBLEServer* server, NimBLEConnInfo& connInfo, int reason) override {
    Serial.println("[BLE] Hub disconnected");

    // Allow the hub to discover and reconnect again.
    NimBLEDevice::startAdvertising();
  }
};

static HeartRateServerCallbacks serverCallbacks;

void setup() {
  Serial.begin(115200);
  NimBLEDevice::init("HealthBLE");
  NimBLEServer *server = NimBLEDevice::createServer();
  server->setCallbacks(&serverCallbacks);
  NimBLEService *svc = server->createService("180D");
  hrChar = svc->createCharacteristic("2A37", NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
  svc->start();
  NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
  adv->addServiceUUID("180D");
  adv->start();
  Serial.println("BLE advertising as HealthBLE");
}

void loop() {
  // TODO(M3): replace with a real sensor (e.g. MAX30102 pulse sensor over I2C)
  uint8_t bpm = 70 + random(-5, 6);
  uint8_t data[2] = { 0x00, bpm };     // flags byte + BPM (8-bit format)
  hrChar->setValue(data, 2);
  hrChar->notify();
  Serial.printf("notify bpm=%d\n", bpm);
  delay(1000);
}
