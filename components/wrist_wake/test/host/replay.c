// Replay a recorded wake: replay PREV_UP < samples.csv  (lines "S,ms,ax,ay,az")
#include <stdio.h>
#include <stdlib.h>
#include "wrist_gesture.h"
int main(int argc, char **argv)
{
    wrist_gesture_detector_t d;
    wrist_gesture_init(&d, argc > 2 ? atoi(argv[2]) : WRIST_GESTURE_RAISE, argc > 1 ? atof(argv[1]) : 0);
    char line[128]; int ms; wrist_accel_t s; wrist_gesture_result_t r = WRIST_GESTURE_PENDING; int n = 0;
    while (r == WRIST_GESTURE_PENDING && fgets(line, sizeof line, stdin)) {
        if (sscanf(line, "S,%d,%f,%f,%f", &ms, &s.ax, &s.ay, &s.az) == 4) { r = wrist_gesture_feed(&d, s); n++; }
    }
    printf("%s after %d ms (min_up %.2f up %.2f dev %.2f)\n", r == WRIST_GESTURE_ACCEPT ? "ACCEPT" : "REJECT", n * 10, d.min_up_before, d.last_mean_up, d.last_dev);
    return 0;
}
