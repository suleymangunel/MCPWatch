#include "clock.h"

#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "esp_log.h"
#include "pcf85063a.h"
#include "settings.h"

static const char *TAG = "clock";
static pcf85063a_dev_t s_rtc;
static bool s_rtc_ok;

#define RTC_REG_SECONDS 0x04
#define RTC_OS_FLAG     0x80        // oscillator stopped: time is not reliable
#define TZ_OFFSET_S     (3 * 3600)  // CLOCK_TZ as seconds east of UTC
// Firmware before v1.00 stored local time in the RTC; convert once.
#define FLAG_RTC_UTC    "rtc_utc"

// struct tm (as UTC) -> epoch, independent of TZ
static time_t utc_mktime(struct tm *t)
{
    setenv("TZ", "UTC0", 1);
    tzset();
    time_t e = mktime(t);
    setenv("TZ", CLOCK_TZ, 1);
    tzset();
    return e;
}

static void build_time_local(struct tm *t)
{
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    char mon[4] = {0};
    memset(t, 0, sizeof(*t));
    sscanf(__DATE__, "%3s %d %d", mon, &t->tm_mday, &t->tm_year);
    sscanf(__TIME__, "%d:%d:%d", &t->tm_hour, &t->tm_min, &t->tm_sec);
    t->tm_mon = (int)((strstr(months, mon) - months) / 3);
    t->tm_year -= 1900;
}

static void write_rtc(time_t utc)
{
    if (!s_rtc_ok) {
        return;
    }
    struct tm n;
    gmtime_r(&utc, &n);
    pcf85063a_datetime_t w = {
        .year = (uint16_t)(n.tm_year + 1900),
        .month = (uint8_t)(n.tm_mon + 1),
        .day = (uint8_t)n.tm_mday,
        .dotw = (uint8_t)n.tm_wday,
        .hour = (uint8_t)n.tm_hour,
        .min = (uint8_t)n.tm_min,
        .sec = (uint8_t)n.tm_sec,
    };
    pcf85063a_set_time_date(&s_rtc, w);  // writing seconds also clears the OS flag
}

void clock_save_system_time(void)
{
    write_rtc(time(NULL));
}

bool clock_init(i2c_master_bus_handle_t bus)
{
    setenv("TZ", CLOCK_TZ, 1);
    tzset();

    if (pcf85063a_init(&s_rtc, bus, PCF85063A_ADDRESS) != ESP_OK) {
        ESP_LOGE(TAG, "RTC not found");
        return false;
    }
    s_rtc_ok = true;

    uint8_t sec_raw = 0;
    pcf85063a_read_register(&s_rtc, RTC_REG_SECONDS, &sec_raw, 1);
    pcf85063a_datetime_t dt;
    pcf85063a_get_time_date(&s_rtc, &dt);

    bool valid = !(sec_raw & RTC_OS_FLAG) && dt.year >= 2025 && dt.year < 2070 &&
                 dt.month >= 1 && dt.month <= 12 && dt.day >= 1 && dt.day <= 31;
    struct tm t = {0};
    time_t utc;
    if (valid) {
        t.tm_year = dt.year - 1900;
        t.tm_mon = dt.month - 1;
        t.tm_mday = dt.day;
        t.tm_hour = dt.hour;
        t.tm_min = dt.min;
        t.tm_sec = dt.sec;
        utc = utc_mktime(&t);
        if (!settings_get_flag(FLAG_RTC_UTC)) {
            utc -= TZ_OFFSET_S;  // old firmware stored local time
            write_rtc(utc);
            settings_set_flag(FLAG_RTC_UTC, true);
            ESP_LOGW(TAG, "RTC converted from local time to UTC");
        }
    } else {
        build_time_local(&t);
        utc = utc_mktime(&t) - TZ_OFFSET_S;
        write_rtc(utc);
        settings_set_flag(FLAG_RTC_UTC, true);
        ESP_LOGW(TAG, "RTC invalid (raw sec 0x%02x, year %u) - set from build time %s %s",
                 sec_raw, dt.year, __DATE__, __TIME__);
    }
    struct timeval tv = {.tv_sec = utc, .tv_usec = 0};
    settimeofday(&tv, NULL);

    struct tm lt;
    localtime_r(&utc, &lt);
    ESP_LOGI(TAG, "local time %04d-%02d-%02d %02d:%02d:%02d", lt.tm_year + 1900, lt.tm_mon + 1,
             lt.tm_mday, lt.tm_hour, lt.tm_min, lt.tm_sec);
    return valid;
}
