#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

// Two volumes, both FAT (long names, folders):
//   "sd"    -> /sdcard  microSD card (mounted on demand)
//   "flash" -> /flash   7 MB "storage" partition in the watch's own flash
#define STORAGE_SD_ROOT    "/sdcard"
#define STORAGE_FLASH_ROOT "/flash"
#define STORAGE_PATH_MAX   256
#define STORAGE_NAME_MAX   128

typedef enum { VOL_SD = 0, VOL_FLASH = 1 } storage_vol_t;

typedef struct {
    char name[STORAGE_NAME_MAX];
    bool is_dir;
    uint32_t size;
    time_t mtime;
} storage_entry_t;

typedef struct {
    bool mounted;
    uint64_t total_bytes;
    uint64_t free_bytes;
    char card_name[16];    // SD only
    uint64_t card_bytes;   // SD only: physical card size (all partitions)
} storage_info_t;

bool storage_mount(storage_vol_t v);           // idempotent
bool storage_is_mounted(storage_vol_t v);
void storage_unmount_all(void);                // before deep sleep
const char *storage_root(storage_vol_t v);
const char *storage_vol_name(storage_vol_t v); // "SD card" / "Watch"
bool storage_vol_from_str(const char *s, storage_vol_t *v);  // "sd" / "flash"
void storage_info(storage_vol_t v, storage_info_t *info);

// Joins root + relative path ("/a/b") and rejects ".." - out must hold STORAGE_PATH_MAX.
bool storage_full_path(storage_vol_t v, const char *rel, char *out);

// Directory listing, folders first then files, both A-Z. Returns count or -1.
int storage_list(const char *dir, storage_entry_t *out, int max);
bool storage_mkdir(const char *path);
// Removes a file or a whole folder tree.
bool storage_remove(const char *path);
bool storage_rename(const char *from, const char *to);
typedef enum {
    SD_FMT_QUICK = 0,   // like Windows quick format: only the FAT partition, others are kept
    SD_FMT_WHOLE = 1,   // new partition table: one FAT partition over the whole card
} storage_fmt_mode_t;

typedef struct {
    bool ok;            // sector 0 could be read
    bool has_mbr;       // false: "superfloppy" (no partition table) or GPT
    int nparts;         // used MBR entries
    int fat_part;       // 1..4: first FAT partition, 0: none
    uint64_t fat_bytes; // size of that partition
    uint64_t card_bytes;
} storage_sd_layout_t;

bool storage_sd_layout(storage_sd_layout_t *l);
bool storage_format_sd(storage_fmt_mode_t mode);
// 0-100 while a format runs (sectors written / sectors f_mkfs will write), -1 when idle
int storage_format_progress(void);

// Flexible search under `dir` (recursive): case-insensitive; "*" and "?" are
// wildcards, without them the pattern matches anywhere in the name.
// Calls cb for every match with the full path; stops after max results.
typedef void (*storage_found_cb_t)(const char *path, const storage_entry_t *e, void *ctx);
int storage_search(const char *dir, const char *pattern, int max, storage_found_cb_t cb, void *ctx);
bool storage_name_matches(const char *name, const char *pattern);

void storage_human_size(uint64_t bytes, char *out, size_t len);
