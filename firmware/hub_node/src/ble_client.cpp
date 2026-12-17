
#include "ble_client.h"
#include <Arduino.h>       // Phuc add: needed for Serial.println()
#include <NimBLEDevice.h>

// TODO(M3): implement this (T03 = 1.5 pts, the highest-value local item!)
// Steps:
//  1. NimBLEDevice::init("");  then NimBLEScan to find a device advertising service 0x180D
//  2. Create NimBLEClient, connect to it
//  3. Get service 0x180D -> characteristic 0x2A37, subscribe to notifications
//  4. In the notify callback, parse byte[1] as BPM and store it
//  5. Handle disconnects: rescan and reconnect
// Reference: NimBLE-Arduino examples "NimBLE_Client".

static BleReading latest = { false, 0 };

// Phuc add
// Protect heart-rate data shared by BLE callback and main loop.
static portMUX_TYPE heartRateMux = portMUX_INITIALIZER_UNLOCKED;

// Phuc add
static NimBLEUUID heartRateService("180D");
// 0x2A37 is the standard BLE Heart Rate Measurement characteristic.
static NimBLEUUID heartRateCharacteristic("2A37");

// Phuc add
// Queue transfers discovered BLE addresses safely to the BLE task.
// Queue items are pointers, not copies of NimBLEAddress objects.
static QueueHandle_t discoveredAddressQueue = nullptr;

// Phuc add
// Store the address of the discovered heart-rate sensor.
// Only the BLE background task owns and modifies this pointer.
static NimBLEAddress* sensorAddress = nullptr;

static NimBLEClient* bleClient = nullptr;

// Phuc add
// Count consecutive failed BLE connection attempts.
static uint8_t connectionFailures = 0;


// Called when the scanner discovers a BLE device.
class HeartRateScanCallbacks : public NimBLEScanCallbacks {
  void onResult(const NimBLEAdvertisedDevice* device) override {

    // Check whether the device advertises Heart Rate service.
    if (device->isAdvertisingService(heartRateService)) {

      Serial.printf(
        "[BLE] Found heart-rate sensor: %s\n",
        device->getAddress().toString().c_str()
      );

      // Phuc add
      // Send the address to the BLE task instead of sharing a pointer.
      NimBLEAddress* address = new NimBLEAddress(device->getAddress());

      if (address != nullptr) {
        if (discoveredAddressQueue != nullptr &&
            xQueueSend(discoveredAddressQueue, &address, 0) == pdTRUE) {

          // Stop scanning after finding the sensor.
          NimBLEDevice::getScan()->stop();

        } else {
          // Avoid memory leaks if the queue is unavailable or full.
          delete address;
        }
      }
    }
  }
};

static HeartRateScanCallbacks scanCallbacks;


// NimBLE automatically calls this function when the sensor sends a new heart-rate measurement.
void onHeartRateNotify(
    NimBLERemoteCharacteristic* characteristic,
    uint8_t* data,
    size_t length,
    bool isNotify) {

  // A valid measurement needs at least a flags byte and BPM data.
  if (data == nullptr || length < 2) {
    return;
  }

  // Bit 0 of the flags byte determines the BPM format.
  bool is16Bit = (data[0] & 0x01) != 0;

  int bpm;

  if (is16Bit) {
    // 16-bit heart-rate format requires 3 bytes.
    if (length < 3) {
      return;
    }

    // BLE transmits the 16-bit value in little-endian order.
    bpm = data[1] | (data[2] << 8);

  } else {
    // 8-bit heart-rate format.
    bpm = data[1];
  }

  // Phuc add
  // Store the latest reading for ble_poll().
  portENTER_CRITICAL(&heartRateMux);
  latest.heartRate = bpm;
  latest.valid = true;
  portEXIT_CRITICAL(&heartRateMux);

  Serial.printf("[BLE] Heart rate received: %d BPM\n", bpm);
}


// Called when the BLE sensor disconnects.
class HeartRateClientCallbacks : public NimBLEClientCallbacks {

  void onDisconnect(NimBLEClient* client, int reason) override {
    Serial.printf("[BLE] Sensor disconnected, reason=%d\n", reason);

    // Phuc add
    // Do not publish a pending measurement after disconnect.
    portENTER_CRITICAL(&heartRateMux);
    latest.valid = false;
    portEXIT_CRITICAL(&heartRateMux);
  }
};

static HeartRateClientCallbacks clientCallbacks;


// Phuc add
// Connect the sensor + subscribe to notifications + check for failures.
// This function runs only inside the BLE background task.
void connectHeartRateSensor() {

  if (sensorAddress == nullptr) {
    return;
  }

  // Create a BLE client if one doesn't exist.
  if (bleClient == nullptr) {
    bleClient = NimBLEDevice::createClient();

    if (bleClient == nullptr) {
      Serial.println("[BLE] Failed to create client");
      connectionFailures++;
      return;
    }

    bleClient->setClientCallbacks(&clientCallbacks);
  }

  // Avoid reconnecting when already connected.
  if (bleClient->isConnected()) {
    return;
  }

  Serial.println("[BLE] Connecting to heart-rate sensor...");

  // Stop immediately if connection fails.
  if (!bleClient->connect(*sensorAddress)) {
    Serial.println("[BLE] Connection failed");
    connectionFailures++;
    return;
  }

  Serial.println("[BLE] Connected successfully!");

  // Find Heart Rate service (0x180D).
  NimBLERemoteService* service =
      bleClient->getService(heartRateService);

  if (service == nullptr) {
    Serial.println("[BLE] Heart Rate service not found");
    connectionFailures++;
    bleClient->disconnect();
    return;
  }

  // Find Heart Rate Measurement characteristic (0x2A37).
  NimBLERemoteCharacteristic* characteristic =
      service->getCharacteristic(heartRateCharacteristic);

  if (characteristic == nullptr) {
    Serial.println("[BLE] Heart Rate characteristic not found");
    connectionFailures++;
    bleClient->disconnect();
    return;
  }

  // Subscribe to notifications.
  if (!characteristic->canNotify()) {
    Serial.println("[BLE] Characteristic does not support notifications");
    connectionFailures++;
    bleClient->disconnect();
    return;
  }

  if (characteristic->subscribe(true, onHeartRateNotify)) {

    // Phuc add
    // Reset failure counter only after successful subscription.
    connectionFailures = 0;

    Serial.println("[BLE] Subscribed to heart-rate notifications!");

  } else {
    Serial.println("[BLE] Subscription failed");
    connectionFailures++;
    bleClient->disconnect();
  }
}


// Phuc add
// Runs BLE connection management separately from the main loop.
void bleTask(void* parameter) {

  while (true) {

    // Phuc add
    // Receive a newly discovered address from the BLE scanner.
    NimBLEAddress* newAddress = nullptr;

    if (discoveredAddressQueue != nullptr &&
        xQueueReceive(discoveredAddressQueue, &newAddress, 0) == pdTRUE) {

      // The BLE task owns the address, so it can safely replace it.
      delete sensorAddress;
      sensorAddress = newAddress;

      connectionFailures = 0;

      Serial.println("[BLE] Received sensor address from scan queue");
    }

    if (sensorAddress != nullptr) {

      // Connect or reconnect if the sensor is disconnected.
      if (bleClient == nullptr || !bleClient->isConnected()) {
        connectHeartRateSensor();
      }

      // Phuc add
      // After 3 failed connections, discard the old address.
      if (connectionFailures >= 3) {
        Serial.println("[BLE] Rescanning for sensor...");

        delete sensorAddress;
        sensorAddress = nullptr;
        connectionFailures = 0;
      }

    } else {

      // No sensor known: restart scanning if necessary.
      NimBLEScan* scan = NimBLEDevice::getScan();

      if (!scan->isScanning()) {
        scan->start(0, false);
        Serial.println("[BLE] Scanning for heart-rate sensor...");
      }
    }

    // Wait 2 seconds before checking again.
    vTaskDelay(pdMS_TO_TICKS(2000));
  }
}


// Phuc add
// Initialize BLE and start the background connection task.
void ble_begin() {

  // TODO(M3)

  // Initialize BLE on the ESP32-S3 hub.
  NimBLEDevice::init("");

  Serial.println("[BLE] Initialized");

  // Phuc add
  // Create a queue that transfers NimBLEAddress pointers.
  discoveredAddressQueue = xQueueCreate(1, sizeof(NimBLEAddress*));

  if (discoveredAddressQueue == nullptr) {
    Serial.println("[BLE] Failed to create address queue");
    return;
  }

  // Configure BLE scanning.
  NimBLEScan* scan = NimBLEDevice::getScan();

  // Active scanning requests additional advertising information.
  scan->setActiveScan(true);
  scan->setScanCallbacks(&scanCallbacks, false);

  // Start scanning continuously.
  scan->start(0, false);

  Serial.println("[BLE] Scanning for heart-rate sensor");

  // Phuc add
  // Create a FreeRTOS task for BLE connection management.
  BaseType_t taskResult = xTaskCreate(
    bleTask,
    "BLE_Task",
    8192,
    nullptr,
    1,
    nullptr
  );

  if (taskResult != pdPASS) {
    Serial.println("[BLE] Failed to create BLE task");
  }
}


// Phuc add
// Return the latest BPM without performing BLE connections.
BleReading ble_poll() {

  portENTER_CRITICAL(&heartRateMux);

  BleReading result = latest;
  latest.valid = false;

  portEXIT_CRITICAL(&heartRateMux);

  return result;
}
