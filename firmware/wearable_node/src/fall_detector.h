#pragma once
#include "config.h"

struct Sample { float ax, ay, az; };  // in g

void  detectorPush(const Sample &s);   // feed one new sample
bool  detectorWindowReady();           // true once per full window
float detectorScore();                 // fall confidence 0..1 for latest window
