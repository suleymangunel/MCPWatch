#pragma once
#include <stdbool.h>
#include <stdint.h>
// Motion from Wi-Fi channel state information: people moving between the
// router and the watch change the per-subcarrier amplitudes. Pings to the
// router (20/s) make it answer with frames we can measure.
bool csi_motion_start(void);   // Wi-Fi must be connected
void csi_motion_stop(void);
// Motion score since the last call: mean (1 - correlation) between each
// frame's normalised amplitude pattern and a ~1 s running reference, x1000.
// jitter (optional): old frame-to-frame metric, for comparison.
float csi_motion_take(uint32_t *frames, float *jitter);
