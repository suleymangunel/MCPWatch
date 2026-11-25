#include "level_service.h"

#include <math.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "settings.h"
#include "wrist_wake.h"

bool level_measure(level_meas_t *out, int samples)
{
    if (samples < 1) samples = 1;
    if (samples > 250) samples = 250;
    level_vec_t sum = {0, 0, 0};
    float tmin = 1e9f, tmax = -1e9f;
    int n = 0;
    float off_r = settings_get_i32("lvl_r", 0) / 100.0f;
    float off_u = settings_get_i32("lvl_u", 0) / 100.0f;
    float off_e = settings_get_i32("lvl_e", 0) / 100.0f;
    for (int i = 0; i < samples; i++) {
        wrist_accel_t a;
        if (wrist_wake_read_accel(&a) == ESP_OK) {
            level_vec_t v = {a.ax, a.ay, a.az};
            sum.x += v.x;
            sum.y += v.y;
            sum.z += v.z;
            float t = level_compute(v, off_r, off_u, off_e).total;
            if (t < tmin) tmin = t;
            if (t > tmax) tmax = t;
            n++;
        }
        if (i + 1 < samples) vTaskDelay(pdMS_TO_TICKS(20));
    }
    if (!n) return false;
    level_vec_t g = {sum.x / n, sum.y / n, sum.z / n};
    out->r = level_compute(g, off_r, off_u, off_e);
    out->noise_deg = tmax - tmin;
    out->samples = n;
    out->calibrated = off_r != 0 || off_u != 0 || off_e != 0;
    return true;
}
