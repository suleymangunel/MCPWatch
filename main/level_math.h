// Spirit level math (pure, host-testable: test/level_test.c).
#pragma once

#include <stdbool.h>

// Sensor -> screen axis mapping. The QMI8658 sits on the back of the PCB, so
// its X/Y are not the screen's right/up. Measured once with the "Axes"
// procedure on the Level screen and stored; default = no change.
typedef struct {
    bool swap_xy;   // sensor Y is screen right, sensor X is screen up
    bool inv_right; // flip the screen-right axis
    bool inv_up;    // flip the screen-up axis
} level_map_t;

void level_set_map(level_map_t m);
level_map_t level_get_map(void);
// Derive the map from two measured tilts relative to flat (sensor axes):
// d_right = gravity change when the RIGHT edge was raised,
// d_up    = gravity change when the TOP edge was raised.
// Returns false if the two movements were not clearly different axes.
bool level_learn_map(float drx, float dry, float dux, float duy, level_map_t *out);

typedef struct {
    float x, y, z;   // filtered gravity, sensor axes, g
} level_vec_t;

typedef enum { LEVEL_SURFACE, LEVEL_EDGE } level_mode_t;

typedef struct {
    level_mode_t mode;
    // surface mode: tilt of the screen plane, degrees (screen axes),
    // + means that side is HIGH; the bubble goes there
    float tilt_right, tilt_up;
    float total;      // overall tilt from flat, degrees
    // edge mode: rotation of the standing watch away from the nearest level
    // position, degrees (+ = clockwise as seen on the screen)
    float edge;
} level_reading_t;

// Map sensor axes to screen axes (right, up, out of the screen).
void level_to_screen(level_vec_t g, float *right, float *up, float *out);
// Compute the reading; offsets (degrees) come from Calibrate.
level_reading_t level_compute(level_vec_t g, float off_right, float off_up, float off_edge);
// Exponential low-pass, alpha 0..1 (higher = faster)
level_vec_t level_filter(level_vec_t prev, level_vec_t now, float alpha);
