#pragma once
// T03: the hub acts as BLE central and reads a sensor from ble_sensor_node.
struct BleReading { bool valid; int heartRate; };
void ble_begin();
BleReading ble_poll();   // non-blocking; returns latest reading
