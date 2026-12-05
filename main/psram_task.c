// Short-lived tasks (file jobs, format) with the stack in PSRAM: a 5 KB internal block for
// the stack could not always be found (fragmentation), and each run left a hole. Tested
// 2026-12-02 (psram_stack_test): with SPIRAM_FETCH_INSTRUCTIONS + SPIRAM_RODATA the flash
// driver keeps the cache on, so NVS / SD / flash-disk writes from a PSRAM stack are fine.
// RULE: no flash mmap (esp_partition_mmap / spi_flash_mmap) in this project - with an mmap
// page left, flash writes disable the cache and a PSRAM-stack task asserts.
//
// Not vTaskDeleteWithCaps(NULL): it creates a helper task with an internal stack and
// aborts when that fails. Here the stack and TCB are static (xTaskCreateStatic), the task
// suspends itself at the end, and the next start deletes it from outside (a suspended task
// is removed at once, so the TCB and stack can be reused safely).
#include "psram_task.h"

#include <assert.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_memory_utils.h"

static const char *TAG = "psram_task";

esp_err_t psram_task_start(psram_task_t *t, TaskFunction_t fn, const char *name, uint32_t stack_bytes,
                           UBaseType_t prio, void *arg)
{
    assert(esp_ptr_internal(&t->tcb));  // the TCB must not be in PSRAM (the slot in EXT_RAM_BSS by mistake)
    if (t->handle) {
        for (int i = 0; i < 50 && eTaskGetState(t->handle) != eSuspended; i++) vTaskDelay(pdMS_TO_TICKS(10));
        if (eTaskGetState(t->handle) != eSuspended) {
            ESP_LOGW(TAG, "%s: the previous run is still working", name);
            return ESP_ERR_INVALID_STATE;
        }
        vTaskDelete(t->handle);
        t->handle = NULL;
    }
    if (!t->stack) t->stack = heap_caps_malloc(stack_bytes, MALLOC_CAP_SPIRAM);
    if (!t->stack) {
        ESP_LOGW(TAG, "%s: no PSRAM for a %lu-byte stack", name, (unsigned long)stack_bytes);
        return ESP_ERR_NO_MEM;
    }
    t->handle = xTaskCreateStatic(fn, name, stack_bytes, arg, prio, t->stack, &t->tcb);
    return t->handle ? ESP_OK : ESP_ERR_NO_MEM;
}

void psram_task_end(void)
{
    vTaskSuspend(NULL);
    for (;;) vTaskDelay(portMAX_DELAY);  // not reached: deleted while suspended
}
