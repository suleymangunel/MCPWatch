// LVGL allocator (CONFIG_LV_USE_CUSTOM_MALLOC): every LVGL object goes to
// PSRAM. With the C library malloc, LVGL's many small allocations landed in
// internal RAM (below CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL) and starved Wi-Fi
// at boot ("Expected to init 16 rx buffer, actual is 9" -> abort -> boot loop).
#include "esp_heap_caps.h"
#include "lvgl.h"

#define CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

void lv_mem_init(void) {}
void lv_mem_deinit(void) {}
lv_mem_pool_t lv_mem_add_pool(void *mem, size_t bytes) { (void)mem; (void)bytes; return NULL; }
void lv_mem_remove_pool(lv_mem_pool_t pool) { (void)pool; }

void *lv_malloc_core(size_t size)
{
    void *p = heap_caps_malloc(size, CAPS);
    return p ? p : heap_caps_malloc(size, MALLOC_CAP_8BIT);  // PSRAM full: fall back
}

void *lv_realloc_core(void *p, size_t new_size)
{
    void *n = heap_caps_realloc(p, new_size, CAPS);
    return n ? n : heap_caps_realloc(p, new_size, MALLOC_CAP_8BIT);
}

void lv_free_core(void *p) { heap_caps_free(p); }

void lv_mem_monitor_core(lv_mem_monitor_t *mon)
{
    lv_memzero(mon, sizeof(*mon));
    mon->total_size = heap_caps_get_total_size(CAPS);
    mon->free_size = heap_caps_get_free_size(CAPS);
    mon->free_biggest_size = heap_caps_get_largest_free_block(CAPS);
}

lv_result_t lv_mem_test_core(void) { return LV_RESULT_OK; }
