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

const clock_zone_t CLOCK_ZONES[] = {
    {"UTC+3  Istanbul, Moscow", "<+03>-3"},  // 0: the default (before the setting the watch was fixed to it)
    {"UTC  (no daylight saving)", "UTC0"},
    {"UTC+0  London, Dublin", "GMT0BST,M3.5.0/1,M10.5.0"},
    {"UTC+0  Lisbon", "WET0WEST,M3.5.0/1,M10.5.0"},
    {"UTC+1  Berlin, Paris, Rome", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"UTC+2  Athens, Helsinki, Kyiv", "EET-2EEST,M3.5.0/3,M10.5.0/4"},
    {"UTC+4  Dubai", "<+04>-4"},
    {"UTC+5  Karachi", "PKT-5"},
    {"UTC+5:30  India", "IST-5:30"},
    {"UTC+7  Bangkok, Jakarta", "<+07>-7"},
    {"UTC+8  Singapore, Beijing", "<+08>-8"},
    {"UTC+9  Tokyo, Seoul", "JST-9"},
    {"UTC+10  Sydney, Melbourne", "AEST-10AEDT,M10.1.0,M4.1.0/3"},
    {"UTC+12  Auckland", "NZST-12NZDT,M9.5.0,M4.1.0/3"},
    {"UTC-3  Sao Paulo, Buenos Aires", "<-03>3"},
    {"UTC-5  New York, Toronto", "EST5EDT,M3.2.0,M11.1.0"},
    {"UTC-6  Chicago", "CST6CDT,M3.2.0,M11.1.0"},
    {"UTC-7  Denver", "MST7MDT,M3.2.0,M11.1.0"},
    {"UTC-7  Phoenix", "MST7"},
    {"UTC-8  Los Angeles, Vancouver", "PST8PDT,M3.2.0,M11.1.0"},
    {"UTC-10  Honolulu", "HST10"},
};
const int CLOCK_ZONES_N = sizeof(CLOCK_ZONES) / sizeof(CLOCK_ZONES[0]);

int clock_zone(void)
{
    int i = settings_get_i32("tz", CLOCK_ZONE_DEFAULT);
    return i >= 0 && i < CLOCK_ZONES_N ? i : CLOCK_ZONE_DEFAULT;
}

static void apply_zone(void)
{
    setenv("TZ", CLOCK_ZONES[clock_zone()].posix, 1);
    tzset();
}

void clock_set_zone(int index)
{
    if (index < 0 || index >= CLOCK_ZONES_N) return;
    settings_set_i32("tz", index);
    apply_zone();
    ESP_LOGI(TAG, "time zone %s (%s)", CLOCK_ZONES[index].label, CLOCK_ZONES[index].posix);
}

// struct tm (as UTC) -> epoch, independent of TZ
static time_t utc_mktime(struct tm *t)
{
    setenv("TZ", "UTC0", 1);
    tzset();
    time_t e = mktime(t);
    apply_zone();
    return e;
}

static void build_time_utc(struct tm *t)  // __DATE__ / __TIME__; CI builds in UTC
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
    apply_zone();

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
        utc = utc_mktime(&t);  // the RTC keeps UTC (the one-time conversion from local time is gone:
                               // it shifted a fresh install with empty settings by 3 hours)
    } else {
        build_time_utc(&t);    // a rough start until NTP; treated as UTC
        utc = utc_mktime(&t);
        write_rtc(utc);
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
