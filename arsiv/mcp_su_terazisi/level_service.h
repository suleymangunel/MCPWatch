#pragma once
#include <stdbool.h>
#include "level_math.h"
// Spirit-level readings for MCP, independent of the Level screen: averages
// accelerometer samples and applies the Level app's calibration and axis map.
typedef struct {
    level_reading_t r;        // with the Level calibration applied
    float noise_deg;          // spread of the total tilt over the samples (vibration / handling)
    int samples;
    bool calibrated;          // Level app calibration stored
} level_meas_t;

// Blocks for samples x 20 ms. Returns false if the sensor cannot be read.
bool level_measure(level_meas_t *out, int samples);
