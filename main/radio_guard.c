#include "radio_guard.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static StaticSemaphore_t s_buf;
static SemaphoreHandle_t s_mux;
static portMUX_TYPE s_init = portMUX_INITIALIZER_UNLOCKED;

void radio_guard_take(void)
{
    taskENTER_CRITICAL(&s_init);  // created once, by whoever comes first
    if (!s_mux) s_mux = xSemaphoreCreateMutexStatic(&s_buf);
    taskEXIT_CRITICAL(&s_init);
    xSemaphoreTake(s_mux, portMAX_DELAY);
}

void radio_guard_give(void) { xSemaphoreGive(s_mux); }
