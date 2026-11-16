#include "ble_client.h"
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

void ble_begin() {
  // TODO(M3)
}
BleReading ble_poll() {
  return latest;
}
