// Crash report, see crash_report.h
#include "crash_report.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_app_desc.h"
#include "esp_core_dump.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "settings.h"
#include "version.h"

static const char *TAG = "crash";

#define VALID_TIME 1735689600  // 2025-01-01: the clock was set

// noted at the first start after a crash; it belongs to the dump with the same pc and first backtrace address
typedef struct {
    uint32_t pc, bt0;
    int64_t t;      // 0: the clock was not set
    char ver[40];   // the firmware version that was running
} meta_t;

static bool crash_restart(void)
{
    switch (esp_reset_reason()) {
    case ESP_RST_PANIC:
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT: return true;
    default: return false;
    }
}

// what is read from the coredump partition; in internal RAM (see read_dump)
typedef struct {
    esp_core_dump_summary_t s;
    char reason[160];  // "" when there is none
    bool ok;
    TaskHandle_t waiter;
} dump_t;

static void read_task(void *arg)
{
    dump_t *d = arg;
    d->ok = esp_core_dump_image_check() == ESP_OK && esp_core_dump_get_summary(&d->s) == ESP_OK;
    if (d->ok && esp_core_dump_get_panic_reason(d->reason, sizeof(d->reason)) != ESP_OK) d->reason[0] = 0;
    xTaskNotifyGive(d->waiter);
    vTaskDelete(NULL);
}

// The dump's summary and panic reason, or NULL when the partition holds none (caller frees). Reading flash
// freezes the cache, and a task whose stack is in PSRAM must not run then: the web server's (httpd) stack is,
// and watch://crash read from it hit the assert s_task_stack_is_sane_when_cache_frozen (2026-12-10). So the
// partition is read by a short task with an internal-RAM stack, into an internal-RAM buffer.
static dump_t *read_dump(void)
{
    dump_t *d = heap_caps_calloc(1, sizeof(*d), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!d) return NULL;
    d->waiter = xTaskGetCurrentTaskHandle();
    // xTaskCreate takes the stack from internal RAM
    if (xTaskCreate(read_task, "crash_read", 4096, d, uxTaskPriorityGet(NULL), NULL) != pdPASS) {
        heap_caps_free(d);
        return NULL;
    }
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    if (!d->ok) {
        heap_caps_free(d);
        return NULL;
    }
    return d;
}

static bool meta_load(meta_t *m, const esp_core_dump_summary_t *s)
{
    nvs_handle_t h;
    size_t len = sizeof(*m);
    if (nvs_open(SETTINGS_NVS_NS, NVS_READONLY, &h) != ESP_OK) return false;
    bool ok = nvs_get_blob(h, "crash_meta", m, &len) == ESP_OK && len == sizeof(*m);
    nvs_close(h);
    uint32_t bt0 = s->exc_bt_info.depth ? s->exc_bt_info.bt[0] : 0;
    return ok && m->pc == s->exc_pc && m->bt0 == bt0;
}

static void meta_save(const esp_core_dump_summary_t *s)
{
    meta_t m = {.pc = s->exc_pc, .bt0 = s->exc_bt_info.depth ? s->exc_bt_info.bt[0] : 0};
    time_t now = time(NULL);
    m.t = now > VALID_TIME ? now : 0;  // a few seconds after the crash
    snprintf(m.ver, sizeof(m.ver), "%s", FW_VERSION);
    nvs_handle_t h;
    if (nvs_open(SETTINGS_NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "crash_meta", &m, sizeof(m));
    nvs_commit(h);
    nvs_close(h);
}

static bool this_firmware(const esp_core_dump_summary_t *s)
{
    char sha[CONFIG_APP_RETRIEVE_LEN_ELF_SHA + 1];
    esp_app_get_elf_sha256(sha, sizeof(sha));
    return !strncmp(sha, (const char *)s->app_elf_sha256, strlen(sha));
}

static int bt_depth(const esp_core_dump_summary_t *s)
{
    int n = (int)s->exc_bt_info.depth;
    int max = (int)(sizeof(s->exc_bt_info.bt) / sizeof(s->exc_bt_info.bt[0]));
    return n < 0 ? 0 : n > max ? max : n;
}

void crash_report_boot(bool log_summary)
{
    bool fresh = crash_restart();
    if (!fresh && !log_summary) return;  // timed silent wake-ups: nothing to do, no flash read
    dump_t *d = read_dump();
    if (!d) return;
    const esp_core_dump_summary_t *s = &d->s;
    if (fresh) meta_save(s);
    if (log_summary) {
        char line[256];
        int n = snprintf(line, sizeof(line), "task %.16s, pc 0x%08lx, backtrace", s->exc_task,
                         (unsigned long)s->exc_pc);
        for (int i = 0; i < bt_depth(s) && n < (int)sizeof(line); i++)
            n += snprintf(line + n, sizeof(line) - n, " 0x%08lx", (unsigned long)s->exc_bt_info.bt[i]);
        ESP_LOGW(TAG, "a crash is recorded: %s", line);
        if (d->reason[0]) ESP_LOGW(TAG, "reason: %s", d->reason);
        meta_t m;
        bool known = meta_load(&m, s);
        ESP_LOGW(TAG, "firmware elf %.16s%s%s%s; read it with watch://crash or idf.py coredump-info",
                 (const char *)s->app_elf_sha256, this_firmware(s) ? " (this firmware)" : " (an older firmware)",
                 known ? ", version " : "", known ? m.ver : "");
    }
    heap_caps_free(d);
}

cJSON *crash_report_json(void)
{
    cJSON *o = cJSON_CreateObject();
    dump_t *d = read_dump();
    cJSON_AddBoolToObject(o, "crash", d != NULL);
    if (!d) return o;
    const esp_core_dump_summary_t *s = &d->s;
    char hex[12];
    cJSON_AddStringToObject(o, "task", s->exc_task);
    if (d->reason[0]) cJSON_AddStringToObject(o, "reason", d->reason);
    snprintf(hex, sizeof(hex), "0x%08lx", (unsigned long)s->exc_pc);
    cJSON_AddStringToObject(o, "pc", hex);
    cJSON *bt = cJSON_AddArrayToObject(o, "backtrace");
    for (int i = 0; i < bt_depth(s); i++) {
        snprintf(hex, sizeof(hex), "0x%08lx", (unsigned long)s->exc_bt_info.bt[i]);
        cJSON_AddItemToArray(bt, cJSON_CreateString(hex));
    }
    if (s->exc_bt_info.corrupted) cJSON_AddBoolToObject(o, "backtrace_corrupted", true);
    if (s->ex_info.exc_cause || s->ex_info.exc_vaddr) {  // a CPU exception (an abort or assert leaves them 0)
        cJSON_AddNumberToObject(o, "exc_cause", s->ex_info.exc_cause);
        snprintf(hex, sizeof(hex), "0x%08lx", (unsigned long)s->ex_info.exc_vaddr);
        cJSON_AddStringToObject(o, "exc_vaddr", hex);
    }
    cJSON_AddStringToObject(o, "firmware_elf_sha256", (const char *)s->app_elf_sha256);
    cJSON_AddBoolToObject(o, "this_firmware", this_firmware(s));
    meta_t m;
    if (meta_load(&m, s)) {
        cJSON_AddStringToObject(o, "firmware", m.ver);
        if (m.t) {
            char ts[24];
            time_t t = (time_t)m.t;
            struct tm tm;
            localtime_r(&t, &tm);
            strftime(ts, sizeof(ts), "%Y-%m-%dT%H:%M:%S", &tm);
            cJSON_AddStringToObject(o, "time", ts);  // the first start after the crash, a few seconds later
        }
    }
    cJSON_AddStringToObject(o, "decode",
                            "xtensa-esp32s3-elf-addr2line -pfiaC -e mcpwatch.elf <pc and backtrace addresses>; the "
                            ".elf of the same firmware (Release asset). This summary holds no memory contents: safe "
                            "to share. The full dump (idf.py coredump-info) is not.");
    heap_caps_free(d);
    return o;
}
