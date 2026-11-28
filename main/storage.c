#include "storage.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "bsp/esp-bsp.h"
#include "esp_log.h"
#include "ff.h"
#include "diskio_impl.h"
#include "diskio_sdmmc.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "sdmmc_cmd.h"
#include "esp_vfs_fat.h"
#include "wear_levelling.h"

static const char *TAG = "storage";
static bool s_sd_mounted, s_flash_mounted;
static wl_handle_t s_wl = WL_INVALID_HANDLE;

const char *storage_root(storage_vol_t v) { return v == VOL_SD ? STORAGE_SD_ROOT : STORAGE_FLASH_ROOT; }
const char *storage_vol_name(storage_vol_t v) { return v == VOL_SD ? "SD card" : "Watch"; }

bool storage_vol_from_str(const char *s, storage_vol_t *v)
{
    if (!strcmp(s, "sd")) { *v = VOL_SD; return true; }
    if (!strcmp(s, "flash")) { *v = VOL_FLASH; return true; }
    return false;
}

bool storage_mount(storage_vol_t v)
{
    if (v == VOL_SD) {
        if (s_sd_mounted) return true;
        esp_err_t err = bsp_sdcard_mount();
        s_sd_mounted = err == ESP_OK;
        if (!s_sd_mounted) {
            ESP_LOGW(TAG, "SD card not mounted: %s", esp_err_to_name(err));
        }
        return s_sd_mounted;
    }
    if (s_flash_mounted) return true;
    const esp_vfs_fat_mount_config_t cfg = {
        .format_if_mount_failed = true,  // first boot after the SPIFFS -> FAT change
        .max_files = 5,
        .allocation_unit_size = CONFIG_WL_SECTOR_SIZE,
    };
    esp_err_t err = esp_vfs_fat_spiflash_mount_rw_wl(STORAGE_FLASH_ROOT, "storage", &cfg, &s_wl);
    s_flash_mounted = err == ESP_OK;
    if (!s_flash_mounted) {
        ESP_LOGE(TAG, "flash FAT mount failed: %s", esp_err_to_name(err));
    }
    return s_flash_mounted;
}

bool storage_is_mounted(storage_vol_t v) { return v == VOL_SD ? s_sd_mounted : s_flash_mounted; }

void storage_unmount_all(void)
{
    if (s_sd_mounted) {
        bsp_sdcard_unmount();
        s_sd_mounted = false;
    }
    if (s_flash_mounted) {
        esp_vfs_fat_spiflash_unmount_rw_wl(STORAGE_FLASH_ROOT, s_wl);
        s_flash_mounted = false;
    }
}

void storage_info(storage_vol_t v, storage_info_t *info)
{
    memset(info, 0, sizeof(*info));
    if (!storage_mount(v)) return;
    info->mounted = true;
    esp_vfs_fat_info(storage_root(v), &info->total_bytes, &info->free_bytes);
    if (v == VOL_SD && bsp_sdcard) {
        strlcpy(info->card_name, bsp_sdcard->cid.name, sizeof(info->card_name));
        info->card_bytes = (uint64_t)bsp_sdcard->csd.capacity * bsp_sdcard->csd.sector_size;
    }
}

bool storage_full_path(storage_vol_t v, const char *rel, char *out)
{
    if (!rel) rel = "";
    if (strstr(rel, "..")) return false;  // no escaping the volume
    while (*rel == '/') rel++;
    int n = snprintf(out, STORAGE_PATH_MAX, "%s%s%s", storage_root(v), *rel ? "/" : "", rel);
    if (n <= 0 || n >= STORAGE_PATH_MAX) return false;
    size_t l = strlen(out);  // drop a trailing slash
    if (l > 1 && out[l - 1] == '/' && strcmp(out, storage_root(v))) out[l - 1] = 0;
    return true;
}

static int cmp_entries(const void *a, const void *b)
{
    const storage_entry_t *x = a, *y = b;
    if (x->is_dir != y->is_dir) return x->is_dir ? -1 : 1;
    return strcasecmp(x->name, y->name);
}

int storage_list(const char *dir, storage_entry_t *out, int max)
{
    DIR *d = opendir(dir);
    if (!d) return -1;
    int n = 0;
    struct dirent *de;
    char p[STORAGE_PATH_MAX + STORAGE_NAME_MAX];
    while ((de = readdir(d)) && n < max) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        storage_entry_t *e = &out[n];
        strlcpy(e->name, de->d_name, sizeof(e->name));
        snprintf(p, sizeof(p), "%s/%s", dir, de->d_name);
        struct stat st;
        if (stat(p, &st) == 0) {
            e->is_dir = S_ISDIR(st.st_mode);
            e->size = e->is_dir ? 0 : (uint32_t)st.st_size;
            e->mtime = st.st_mtime;
        } else {
            e->is_dir = de->d_type == DT_DIR;
            e->size = 0;
            e->mtime = 0;
        }
        n++;
    }
    closedir(d);
    qsort(out, n, sizeof(out[0]), cmp_entries);
    return n;
}

bool storage_mkdir(const char *path)
{
    return mkdir(path, 0777) == 0 || errno == EEXIST;
}

bool storage_remove(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0) return false;
    if (!S_ISDIR(st.st_mode)) return unlink(path) == 0;

    DIR *d = opendir(path);
    if (!d) return false;
    struct dirent *de;
    bool ok = true;
    char *child = malloc(STORAGE_PATH_MAX + STORAGE_NAME_MAX);
    if (!child) { closedir(d); return false; }
    while ((de = readdir(d))) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        snprintf(child, STORAGE_PATH_MAX + STORAGE_NAME_MAX, "%s/%s", path, de->d_name);
        ok &= storage_remove(child);
    }
    closedir(d);
    free(child);
    return ok && rmdir(path) == 0;
}

bool storage_rename(const char *from, const char *to)
{
    return rename(from, to) == 0;
}

/* ---------- format progress: count sectors written by f_mkfs ---------- */
// During a format the SD diskio driver is swapped for this thin wrapper that
// calls the same sdmmc functions and counts written sectors. f_mkfs writes a
// predictable amount (boot sectors + 2 FATs + root directory), so
// written / expected is a real percentage.
static volatile uint32_t s_fmt_written, s_fmt_expected;
static volatile bool s_fmt_running;

static DSTATUS w_init(BYTE p) { (void)p; return 0; }
static DSTATUS w_status(BYTE p) { (void)p; return 0; }
static DRESULT w_read(BYTE p, BYTE *b, uint32_t sec, UINT n)
{
    (void)p;
    return sdmmc_read_sectors(bsp_sdcard, b, sec, n) == ESP_OK ? RES_OK : RES_ERROR;
}
static DRESULT w_write(BYTE p, const BYTE *b, uint32_t sec, UINT n)
{
    (void)p;
    esp_err_t e = sdmmc_write_sectors(bsp_sdcard, b, sec, n);
    s_fmt_written += n;
    return e == ESP_OK ? RES_OK : RES_ERROR;
}
static DRESULT w_ioctl(BYTE p, BYTE cmd, void *buff)
{
    (void)p;
    switch (cmd) {
    case CTRL_SYNC: return RES_OK;
    case GET_SECTOR_COUNT: *((DWORD *)buff) = bsp_sdcard->csd.capacity; return RES_OK;
    case GET_SECTOR_SIZE: *((WORD *)buff) = bsp_sdcard->csd.sector_size; return RES_OK;
    default: return RES_ERROR;  // same answers as the IDF sdmmc driver (no block size, no trim)
    }
}
static const ff_diskio_impl_t s_count_impl = {
    .init = w_init, .status = w_status, .read = w_read, .write = w_write, .ioctl = w_ioctl,
};

// sectors f_mkfs will write for a volume of vol_sectors with cluster size au
static uint32_t expected_sectors(uint64_t vol_sectors, uint32_t au)
{
    uint32_t spc = au / 512;
    uint64_t nclst = vol_sectors / spc;
    bool fat32 = nclst > 65525;
    uint64_t fat_bytes = nclst * (fat32 ? 4 : 2);
    uint32_t fat_secs = (uint32_t)((fat_bytes + 511) / 512);
    uint32_t root = fat32 ? spc : 32;
    return 2 * fat_secs + root + 16;
}

int storage_format_progress(void)
{
    if (!s_fmt_running) return -1;
    if (!s_fmt_expected) return 0;
    uint32_t pct = (uint32_t)((uint64_t)s_fmt_written * 100 / s_fmt_expected);
    return pct > 99 ? 99 : (int)pct;
}

static bool is_fat_type(uint8_t t)
{
    return t == 0x01 || t == 0x04 || t == 0x06 || t == 0x0B || t == 0x0C || t == 0x0E;
}

bool storage_sd_layout(storage_sd_layout_t *l)
{
    memset(l, 0, sizeof(*l));
    if (!storage_mount(VOL_SD) || !bsp_sdcard) return false;
    l->card_bytes = (uint64_t)bsp_sdcard->csd.capacity * bsp_sdcard->csd.sector_size;
    uint8_t *mbr = heap_caps_malloc(512, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!mbr) return false;
    if (sdmmc_read_sectors(bsp_sdcard, mbr, 0, 1) == ESP_OK && mbr[510] == 0x55 && mbr[511] == 0xAA) {
        l->ok = true;
        // a FAT boot sector (no partition table) starts with a jump instruction
        bool boot_sector = (mbr[0] == 0xEB || mbr[0] == 0xE9) &&
                           (!memcmp(mbr + 0x36, "FAT", 3) || !memcmp(mbr + 0x52, "FAT", 3));
        bool gpt = mbr[446 + 4] == 0xEE;
        if (!boot_sector && !gpt) {
            l->has_mbr = true;
            for (int i = 0; i < 4; i++) {
                const uint8_t *e = mbr + 446 + 16 * i;
                if (!e[4]) continue;
                l->nparts++;
                if (!l->fat_part && is_fat_type(e[4])) {
                    l->fat_part = i + 1;
                    uint32_t secs = e[12] | e[13] << 8 | e[14] << 16 | (uint32_t)e[15] << 24;
                    l->fat_bytes = (uint64_t)secs * 512;
                }
            }
        }
    }
    free(mbr);
    ESP_LOGI(TAG, "SD layout: mbr %d, %d partitions, FAT in #%d (%llu bytes), card %llu bytes",
             l->has_mbr, l->nparts, l->fat_part, l->fat_bytes, l->card_bytes);
    return l->ok;
}

bool storage_format_sd(storage_fmt_mode_t mode)
{
    if (!storage_mount(VOL_SD)) return false;
    storage_sd_layout_t lay;
    storage_sd_layout(&lay);
    uint64_t target = lay.card_bytes;

    // Quick: point FatFs at the existing FAT partition (VolToPart .pt = 1..4).
    // f_mkfs then rewrites only that partition's boot sector, FATs and root
    // directory; the MBR keeps all other partitions (it only updates this
    // partition's type byte). Whole: .pt = 0 makes f_mkfs create a new MBR
    // with one partition over the full card.
    BYTE pdrv = ff_diskio_get_pdrv_card(bsp_sdcard);
    bool keep = mode == SD_FMT_QUICK && lay.has_mbr && lay.fat_part > 0;
    if (keep) {
        VolToPart[pdrv].pt = (BYTE)lay.fat_part;
        target = lay.fat_bytes;
    }
    // Quick format either way: tables only, the data area is not overwritten.
    esp_vfs_fat_mount_config_t cfg = {
        .format_if_mount_failed = false,
        .max_files = 5,
        // bigger clusters on big volumes = smaller FAT = faster (Windows: 32 KB from 32 GB)
        .allocation_unit_size = target >= 32ULL * 1024 * 1024 * 1024 ? 32 * 1024 : 16 * 1024,
    };
    s_fmt_written = 0;
    s_fmt_expected = expected_sectors(target / 512, cfg.allocation_unit_size);
    s_fmt_running = true;
    ff_diskio_register(pdrv, &s_count_impl);
    int64_t t0 = esp_timer_get_time();
    ESP_LOGD(TAG, "format start: internal free %u largest %u, DMA free %u largest %u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA));
    esp_err_t err = esp_vfs_fat_sdcard_format_cfg(STORAGE_SD_ROOT, bsp_sdcard, &cfg);
    ff_diskio_register_sdmmc(pdrv, bsp_sdcard);  // back to the normal driver
    s_fmt_running = false;
    ESP_LOGI(TAG, "format wrote %lu sectors (expected %lu)", (unsigned long)s_fmt_written,
             (unsigned long)s_fmt_expected);
    if (keep) {
        VolToPart[pdrv].pt = 0;  // back to auto-detect (finds the same first FAT partition)
    }
    ESP_LOGI(TAG, "SD format (%s%s): %s, %lld ms", mode == SD_FMT_QUICK ? "quick" : "whole card",
             keep ? ", partition kept" : "", esp_err_to_name(err), (esp_timer_get_time() - t0) / 1000);
    return err == ESP_OK;
}

/* ---------- search ---------- */

static bool wild_match(const char *p, const char *s)
{
    // classic * ? matcher, case-insensitive
    const char *star = NULL, *ss = s;
    while (*s) {
        if (*p == '?' || tolower((unsigned char)*p) == tolower((unsigned char)*s)) {
            p++; s++;
        } else if (*p == '*') {
            star = p++; ss = s;
        } else if (star) {
            p = star + 1; s = ++ss;
        } else {
            return false;
        }
    }
    while (*p == '*') p++;
    return !*p;
}

bool storage_name_matches(const char *name, const char *pattern)
{
    if (!pattern || !*pattern) return true;
    if (strpbrk(pattern, "*?")) return wild_match(pattern, name);
    // plain text: every space-separated word must appear somewhere in the name
    char words[STORAGE_NAME_MAX];
    strlcpy(words, pattern, sizeof(words));
    char *save = NULL;
    for (char *w = strtok_r(words, " ", &save); w; w = strtok_r(NULL, " ", &save)) {
        if (!strcasestr(name, w)) return false;
    }
    return true;
}

typedef struct {
    const char *pattern;
    int max, found;
    storage_found_cb_t cb;
    void *ctx;
} search_t;

static void walk(search_t *s, const char *dir, int depth)
{
    if (depth > 12 || s->found >= s->max) return;
    DIR *d = opendir(dir);
    if (!d) return;
    char *p = malloc(STORAGE_PATH_MAX + STORAGE_NAME_MAX);
    if (!p) { closedir(d); return; }
    struct dirent *de;
    while ((de = readdir(d)) && s->found < s->max) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        snprintf(p, STORAGE_PATH_MAX + STORAGE_NAME_MAX, "%s/%s", dir, de->d_name);
        struct stat st;
        if (stat(p, &st) != 0) continue;
        storage_entry_t e = {0};
        strlcpy(e.name, de->d_name, sizeof(e.name));
        e.is_dir = S_ISDIR(st.st_mode);
        e.size = e.is_dir ? 0 : (uint32_t)st.st_size;
        e.mtime = st.st_mtime;
        if (storage_name_matches(e.name, s->pattern)) {
            s->found++;
            s->cb(p, &e, s->ctx);
        }
        if (e.is_dir) walk(s, p, depth + 1);
    }
    closedir(d);
    free(p);
}

int storage_search(const char *dir, const char *pattern, int max, storage_found_cb_t cb, void *ctx)
{
    search_t s = {.pattern = pattern, .max = max, .cb = cb, .ctx = ctx};
    walk(&s, dir, 0);
    return s.found;
}

void storage_human_size(uint64_t b, char *out, size_t len)
{
    if (b < 1024) snprintf(out, len, "%u B", (unsigned)b);
    else if (b < 1024 * 1024) snprintf(out, len, "%.1f KB", b / 1024.0);
    else if (b < 1024ULL * 1024 * 1024) snprintf(out, len, "%.1f MB", b / 1048576.0);
    else snprintf(out, len, "%.2f GB", b / 1073741824.0);
}
