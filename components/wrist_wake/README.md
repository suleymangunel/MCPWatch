# wrist_wake

`wrist_wake` is an ESP-IDF component for ESP32-S3 watches with a QMI8658 motion sensor. It puts the watch into **deep sleep** and wakes it up when you **raise your wrist**.
It was first tuned on a Waveshare ESP32-S3-Touch-AMOLED-2.06, with data measured while the watch was worn on the wrist (2026-11-18).

## Flow

```
screen on ──(the app calls wrist_wake_sleep())──► deep sleep
                                                   │  QMI8658 "wake-on-motion" armed
                                                   │  (wrist-raise threshold 80 mg)
motion threshold exceeded ◄───────────────────────┘
   │
   ▼
ESP boots, the screen stays OFF, the accelerometer is watched for ~2.5 s
   ├─ the gesture matches  → wrist_wake_start() returns, the app turns the screen on
   └─ it does not match    → straight back to deep sleep (the app code never runs)

BOOT button / timer / first power-on → wrist_wake_start() always returns
```

## Usage

The component lives in the project's `components/wrist_wake` folder; ESP-IDF finds it by itself,
no line in `idf_component.yml` is needed. To use it in another project, copy the folder into that
project's `components/` folder, or point to it with `path:`:
```yaml
dependencies:
  wrist_wake:
    path: ../MCPWatch/components/wrist_wake
```

`app_main()`:
```c
#include "wrist_wake.h"

static void screen_off(void *ctx) { /* panel sleep, touch and audio off */ }

void app_main(void)
{
    wrist_wake_config_t cfg = WRIST_WAKE_DEFAULT_CONFIG();
    cfg.i2c_bus = bsp_i2c_get_handle();
    cfg.gesture = gesture_from_settings;      // WRIST_GESTURE_RAISE
    cfg.before_sleep = screen_off;
    wrist_wake_info_t info;
    wrist_wake_start(&cfg, &info);   // does not return here on a rejected wake

    /* screen, UI ... */

    if (idle_ms > 15000) wrist_wake_sleep();   // does not return
}
```

| Setting | Default | Description |
|---|---|---|
| `imu_addr` | `0x6B` | QMI8658 address |
| `imu_int_gpio` | `GPIO_NUM_21` | QMI8658 INT1. **Must be an RTC pin (0–21 on the S3).** |
| `button_gpio` | `GPIO_NUM_0` | Active-low wake button; `GPIO_NUM_NC` = none |
| `wom_mg_raise` | 80 | Wake threshold in wrist-raise mode (mg) |
| `wom_mg_shake` | 200 | Wake threshold in double-shake mode (mg) |
| `timer_wake_s` | 0 | Wake every N seconds (0 = off) |
| `dump_samples` | true | Write the samples to USB after each check (skipped when USB is not connected) |

Extra functions:
- `wrist_wake_face_up()`: returns the watch's current "face up" value. Flat face up +1, on its side 0, face down -1.
- `wrist_wake_set_gesture()`: changes the gesture type. Storing it persistently is the app's job.
- `wrist_wake_set_sources(button, motion)`: chooses which sources wake the watch from deep sleep (default: both). Both cannot be turned off at once; the button stays on. With motion off, the IMU is powered down during sleep.
- `wrist_wake_read_accel()`: one accelerometer reading while awake (the app's own use, e.g. a spirit level).
- `wrist_wake_set_next_timer(seconds)`: a one-off timer wake for the next sleep only (alarms, timed checks).
- `wrist_wake_reason_str()`: the wake reason as text, for logs.

All thresholds can be changed at build time, for example `-DWRIST_RAISE_UP_MIN=0.45f`. The list is in `include/wrist_gesture.h`.

## How a wrist raise is recognised

**All** three conditions must hold:
1. **The watch face points up:** the gravity component perpendicular to the screen is ≥ 0.50 (tilted 60° at most).
2. **The watch is still:** over the last 300 ms the movement on every axis is ≤ 0.15 g.
3. **The watch was not face up before:** the lowest **calm** value before sleep or within the window is ≤ 0.45. This keeps a watch lying face up on a table from waking when the table is hit, and keeps the screen dark while typing at a keyboard.

## Lessons from the measurements (all solved in the library)

| Problem | Measurement | Fix |
|---|---|---|
| Waveshare `qmi8658_enable_wake_on_motion()` does not work | It writes the threshold but does not send the CTRL9 "write WoM setting" command | Registers are written directly and the CTRL9 handshake is performed |
| The filter "rings" when switching from sleep mode to normal mode | ±8 g for 560 ms | The sensor is soft-reset on wake; the ringing drops to 20 ms |
| The first readings after a reset are invalid | First ~20 ms: −8 g on every axis | Wait 25 ms and drop 2 samples |
| A table hit gives a single "tilted" sample | `up` 1.06 → 0.15 (one sample) | Only calm samples with \|a\| ≈ 1 g count for the orientation decision |
| A 48° tilted glance was rejected | `up` 0.67 | Threshold 0.70 → 0.50 |
| A late raise ran past the window | The raise started at 1.1–1.4 s | Window 1.5 → 2.5 s; on a reject the "lowest" orientation is kept |
| QMI8658 INT1 is not a fixed level | The level toggles on every event | The pin is read before sleep and the wake uses the opposite level |
| Pressing the button shakes the watch; the motion wake comes before the button | BOOT presses were rejected as "no gesture" and lost | The button is also read during the motion check; if pressed, wake at once |
| Wake latency | ~100–130 ms from boot to the first sample, +~60 ms for the sensor reset | `CONFIG_BOOTLOADER_SKIP_VALIDATE_IN_DEEP_SLEEP=y` is recommended |

Measured acceleration peaks (|a| − 1 g):

| Movement | Peak |
|---|---|
| Wrist raise | 0.3–0.5 g |
| Walking | up to 0.71 g |
| Hitting a table with the watch on the wrist | 0.98 g |
| Shaking the wrist | 0.6–0.92 g |

## Double shake: EXPERIMENTAL

Double shake is not reliable yet, for two reasons:
- Walking and table hits produce accelerations of the same size (see the table), so acceleration alone cannot tell them apart.
- A quick "tap-tap" is over before the ESP has booted and started sampling (~0.3 s).

It does work with a "shake, wait 1 second, shake" rhythm. Planned for a real fix:
- The QMI8658 FIFO: read the motion history recorded during sleep.
- The gyroscope: wrist rotation speed becomes the distinguishing feature.

## Tests

```bash
test/host/run_tests.sh
```
- **Synthetic cases:** `test/host/gesture_test.c`.
- **Real recordings:** `test/data/*.csv`. These are labelled wake recordings taken from the watch: wrist raise, lowering the arm, walking, table hits. Run the tests after every threshold change; if a real behaviour breaks, a test fails.
- **Adding a recording:** with `dump_samples=true`, put the `S,ms,ax,ay,az` lines from the USB log into a `.csv` file. The first line must be `# expect=ACCEPT|REJECT prev_up=<value from the log>`.

## Power management (automatic light sleep)

If the app enables `CONFIG_PM_ENABLE` with tickless idle and `light_sleep_enable`, switch light sleep off and clear
the wake sources in `before_sleep`, before the library arms its own:
```c
esp_pm_config_t pm = { .max_freq_mhz = 240, .min_freq_mhz = 240, .light_sleep_enable = false };
esp_pm_configure(&pm);
esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
```
Without this, wake sources and pad settings left by the automatic light sleep made the deep-sleep wake unreliable on
the ESP32-S3 (the button needed several presses, motion never woke it). The library also sets the sleep direction and
pull of the wake pins itself.

## Porting to another board
- `imu_int_gpio` must be an RTC pin.
- Check the sensor orientation: with the watch face up, `wrist_wake_face_up()` should return ≈ +1. If it is inverted, use `-DWRIST_FACE_UP_SIGN=1.0f`.
- Turn off the screen, touch and audio in `before_sleep`. The library does not touch board-specific hardware.
