// The volume roots and the path check of storage.c, kept apart from the ESP-IDF code so that the host test
// (test/storage_path_test.c) can build them: every path from the web file manager and the Files app goes
// through storage_full_path.
#include <stdio.h>
#include <string.h>

#include "storage.h"

const char *storage_root(storage_vol_t v) { return v == VOL_SD ? STORAGE_SD_ROOT : STORAGE_FLASH_ROOT; }

const char *storage_vol_name(storage_vol_t v) { return v == VOL_SD ? "SD card" : "Watch"; }

bool storage_vol_from_str(const char *s, storage_vol_t *v)
{
    if (!strcmp(s, "sd")) { *v = VOL_SD; return true; }
    if (!strcmp(s, "flash")) { *v = VOL_FLASH; return true; }
    return false;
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
