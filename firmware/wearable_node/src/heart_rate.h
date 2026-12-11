#pragma once

// Initialize the optional MAX30102 heart-rate sensor after Wire.begin().
bool heartRateBegin();

// Poll the sensor and print a BPM status line about once per second.
void heartRateUpdate();

// Read-only status for the phone dashboard.
bool heartRateReady();    // MAX30102 found and initialised
int  heartRateBpm();      // 0 = no valid BPM yet
int  heartRateSpo2();     // blood oxygen in %, 0 = no valid value yet (reference only, not medical)
bool heartRateFinger();   // finger detected
long heartRateIr();       // raw IR value
