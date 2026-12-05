// Host test of storage_full_path (main/storage_path.c): every path from the web file manager and the Files
// app goes through it, so it must never leave the volume and never overflow.
//   cc -Wall -Wextra -Werror -I../main storage_path_test.c ../main/storage_path.c -o /tmp/spt && /tmp/spt
#include <stdio.h>
#include <string.h>

#include "storage.h"

static int fails, checks;

static void ok(storage_vol_t v, const char *rel, const char *want)
{
    char out[STORAGE_PATH_MAX];
    checks++;
    if (!storage_full_path(v, rel, out)) {
        printf("FAIL refused \"%s\", want \"%s\"\n", rel ? rel : "(null)", want);
        fails++;
    } else if (strcmp(out, want)) {
        printf("FAIL \"%s\" -> \"%s\", want \"%s\"\n", rel ? rel : "(null)", out, want);
        fails++;
    }
}

static void refused(storage_vol_t v, const char *rel)
{
    char out[STORAGE_PATH_MAX];
    checks++;
    if (storage_full_path(v, rel, out)) {
        printf("FAIL accepted \"%s\" -> \"%s\"\n", rel, out);
        fails++;
    }
}

int main(void)
{
    // the root of each volume
    ok(VOL_SD, NULL, "/sdcard");
    ok(VOL_SD, "", "/sdcard");
    ok(VOL_SD, "/", "/sdcard");
    ok(VOL_FLASH, "/", "/flash");
    ok(VOL_SD, "///", "/sdcard");
    // ordinary paths, with or without the leading slash, a trailing slash dropped
    ok(VOL_SD, "/photo.jpg", "/sdcard/photo.jpg");
    ok(VOL_SD, "photo.jpg", "/sdcard/photo.jpg");
    ok(VOL_SD, "/a/b/c.txt", "/sdcard/a/b/c.txt");
    ok(VOL_FLASH, "/notes/", "/flash/notes");
    ok(VOL_SD, "/ClaudeBuddyFolder/buddy-demo/manifest.json", "/sdcard/ClaudeBuddyFolder/buddy-demo/manifest.json");
    ok(VOL_SD, "/Türkçe ğüşöçı.txt", "/sdcard/Türkçe ğüşöçı.txt");
    ok(VOL_SD, "/.hidden", "/sdcard/.hidden");
    // no way out of the volume
    refused(VOL_SD, "..");
    refused(VOL_SD, "/..");
    refused(VOL_SD, "/../flash/x");
    refused(VOL_SD, "/a/../../etc");
    refused(VOL_FLASH, "a/..");
    refused(VOL_SD, "/a/..b");  // stricter than needed: any ".." is refused (also a name like "x..y")
    // nothing longer than STORAGE_PATH_MAX - 1 (the buffer), checked at the exact limit
    char rel[400];
    int room = STORAGE_PATH_MAX - 1 - (int)strlen("/sdcard/");  // longest name that still fits
    rel[0] = '/';
    memset(rel + 1, 'x', room);
    rel[1 + room] = 0;
    char want[sizeof(rel) + 8];  // room for any rel: GCC checks the snprintf below against it
    snprintf(want, sizeof(want), "/sdcard%s", rel);
    ok(VOL_SD, rel, want);
    rel[1 + room] = 'x';
    rel[2 + room] = 0;
    refused(VOL_SD, rel);
    memset(rel + 1, 'y', sizeof(rel) - 2);
    rel[sizeof(rel) - 1] = 0;
    refused(VOL_SD, rel);
    // the volume names used by the web API
    storage_vol_t v;
    checks++;
    if (!storage_vol_from_str("sd", &v) || v != VOL_SD || !storage_vol_from_str("flash", &v) || v != VOL_FLASH ||
        storage_vol_from_str("SD", &v) || storage_vol_from_str("", &v) || storage_vol_from_str("../sd", &v)) {
        printf("FAIL storage_vol_from_str\n");
        fails++;
    }
    printf("storage paths: %d checks, %d failed - %s\n", checks, fails, fails ? "FAILED" : "ALL PASSED");
    return fails != 0;
}
