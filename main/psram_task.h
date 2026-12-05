#pragma once
// A short-lived task with its stack in PSRAM (see psram_task.c).
#include <stdbool.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

typedef struct {
    StaticTask_t tcb;     // must be in internal RAM: keep the struct out of EXT_RAM_BSS
    StackType_t *stack;   // PSRAM, allocated once and reused
    TaskHandle_t handle;  // the last run (suspended when it ended)
} psram_task_t;

// Starts fn on the PSRAM stack. The previous run of the same slot must have ended with
// psram_task_end(); it is deleted here. ESP_OK; ESP_ERR_INVALID_STATE: the previous run still
// works (busy); ESP_ERR_NO_MEM: no PSRAM for the stack, or the task could not be created.
esp_err_t psram_task_start(psram_task_t *t, TaskFunction_t fn, const char *name, uint32_t stack_bytes,
                           UBaseType_t prio, void *arg);
// Last call of the task function instead of vTaskDelete(NULL).
void psram_task_end(void) __attribute__((noreturn));
