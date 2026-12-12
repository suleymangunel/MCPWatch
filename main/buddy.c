// Claude Desktop "Hardware Buddy" protocol (BLE, see buddy.h). Two tasks:
//  - rx:  joins the NUS bytes into lines, parses the JSON, answers commands and
//         keeps the session / permission-prompt state from the heartbeat snapshots
//  - ask: shows a pending permission prompt on the question screen (Allow / Deny)
//         and sends the decision; closes the question when the prompt goes away
//         (answered on the computer, or the link dropped)
#include "esp_attr.h"
#include "buddy.h"

#include <stdio.h>
#include <string.h>

#include "ble.h"
#include "bsp/esp-bsp.h"
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "glass_theme.h"
#include "lvgl.h"
#include "nvs.h"
#include "power.h"
#include "storage.h"
#include "ui_common.h"
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>
#include "esp_heap_caps.h"
#include "settings.h"
#include "ui.h"
#include "ui_ask.h"
#include "file_server.h"
#include "queue_client.h"
#include "wifi_mgr.h"

static const char *TAG = "buddy";

#define RX_BUF       8192
#define BUDDY_LINE_MAX     6144   // turn events are capped at 4 KB by the desktop
#define ASK_TIMEOUT_S 300   // then the prompt stays answerable on the computer only

static StreamBufferHandle_t s_rx;
static SemaphoreHandle_t s_mux;  // guards the prompt state below
static TaskHandle_t s_ask_task;

static bool s_prompt;                // the last snapshot carried a permission prompt
static char s_prompt_id[64], s_prompt_tool[48];
static EXT_RAM_BSS_ATTR char s_prompt_hint[4096];  // whole: the card keeps a long one to its head and tail (ui_ask.h)
/* Claude Desktop for Windows (seen 2026-12-12) reports "waiting 1" in its heartbeats but sends no "prompt" for some
 * tools (Write, Edit: no prompt; Bash: the prompt comes); Claude Desktop for macOS sends them all. A permission
 * left to Bluetooth then showed only on the computer. When heartbeats have reported a waiting session for
 * NO_PROMPT_US without any prompt (by time: not every heartbeat carries "waiting", seen 32 a minute), the tool of the
 * hook last left to Bluetooth is noted for the linked computer (its Bluetooth identity address, up to NP_PEERS
 * computers), and the Code tab's hook asks on the watch over Wi-Fi for it (buddy_sends_prompts). A prompt for that
 * tool from that computer takes it off again. Kept over deep sleep and reconnects (RTC memory, 4 x 16 bytes).
 * The linked computer's IP address is learned too (a hook and a Bluetooth prompt for the same tool within
 * PAIR_US, or a hook whose wait shows up in the heartbeats): a Desktop hook from another computer (two computers
 * with Claude Desktop, Bluetooth linked to one) is not left to Bluetooth, where it would show nowhere (2026-12-12). */
#define NO_PROMPT_US (6 * 1000000LL)
#define WAIT_GAP_US (15 * 1000000LL)  // no waiting heartbeat this long: a new wait starts the clock again
#define NP_PEERS 4
static const char *const NP_TOOLS[] = {"Write", "Edit", "MultiEdit", "NotebookEdit", "Bash", "PowerShell", "WebFetch",
                                        "WebSearch", "Read", "Glob", "Grep", "Task", "Agent", "Skill", "mcp__"};
typedef struct {
    uint8_t addr[6];
    uint8_t used;
    uint16_t tools;  // bit i: NP_TOOLS[i]'s prompt does not come over Bluetooth from this computer
    uint32_t ip;     // its IPv4 address as the hooks come from it, 0 = not known yet
} np_peer_t;
static RTC_DATA_ATTR np_peer_t s_np[NP_PEERS];
static RTC_DATA_ATTR uint8_t s_np_next;  // full: the slot used longest ago is taken over
static char s_left_tool[32];             // the hook last left to Bluetooth
static int64_t s_left_us;
static uint32_t s_left_ip;
static int64_t s_prompt_at_us;           // when the current Bluetooth prompt came
#define PAIR_US (3 * 1000000LL)          // a hook and a prompt for one tool this close are the same question
static int64_t s_wait_first_us, s_wait_last_us;
static char s_hook_tool[32];             // the hook question open on the watch (over Wi-Fi), or just answered
static bool s_hook_open;
static int64_t s_hook_end_us;
#define HOOK_SAME_US (5 * 1000000LL)     // a Bluetooth prompt this soon after the hook's answer is the same question

static int np_bit(const char *tool)
{
    if (!tool) return -1;
    if (!strncmp(tool, "mcp__", 5)) return 14;
    for (int i = 0; i < 14; i++)
        if (!strcmp(NP_TOOLS[i], tool)) return i;
    return -1;
}

static np_peer_t *np_peer(bool create)
{
    uint8_t a[6];
    if (!ble_peer_id(a)) return NULL;
    for (int i = 0; i < NP_PEERS; i++)
        if (s_np[i].used && !memcmp(s_np[i].addr, a, 6)) return &s_np[i];
    if (!create) return NULL;
    np_peer_t *p = &s_np[s_np_next % NP_PEERS];
    s_np_next = (s_np_next + 1) % NP_PEERS;
    memset(p, 0, sizeof(*p));
    memcpy(p->addr, a, 6);
    p->used = 1;
    return p;
}

static void np_learn_ip(np_peer_t *p, uint32_t ip)
{
    if (!p || !ip || p->ip == ip) return;
    p->ip = ip;
    const uint8_t *b = (const uint8_t *)&ip;  // network order
    ESP_LOGI(TAG, "the linked Claude Desktop's hooks come from %u.%u.%u.%u", b[0], b[1], b[2], b[3]);
}

static bool np_has(const char *tool)
{
    int b = np_bit(tool);
    np_peer_t *p = b >= 0 ? np_peer(false) : NULL;
    return p && (p->tools & (1u << b));
}

static char s_handled_id[64];        // last prompt we answered or gave up on: not asked again
static bool s_asking;                // our question is on the screen
static char s_asking_id[64];
static volatile int s_running, s_waiting, s_total;
static volatile int64_t s_last_snap_us;  // 0 = none since the link came up
static double s_tokens_today;
static char s_msg[120];
static EXT_RAM_BSS_ATTR char s_entries[BUDDY_ENTRIES][120];
static int s_n_entries;
static uint32_t s_appr, s_deny;      // decisions sent from the watch (status "stats")
static char s_name[32], s_owner[32]; // set by the desktop ("name" / "owner")

// "vel": seconds from a prompt on the screen to the answer, median of the last VEL_N
#define VEL_N 16
static struct {
    uint8_t n, head;
    uint16_t s[VEL_N];
} s_vel;

/* ---------- kept in NVS: display name, decision counts, answer times ---------- */

static void store_load(void)
{
    nvs_handle_t h;
    if (nvs_open(SETTINGS_NVS_NS, NVS_READONLY, &h) != ESP_OK) return;
    size_t l = sizeof(s_name);
    if (nvs_get_str(h, "bd_name", s_name, &l) != ESP_OK) s_name[0] = 0;
    nvs_get_u32(h, "bd_appr", &s_appr);
    nvs_get_u32(h, "bd_deny", &s_deny);
    l = sizeof(s_vel);
    if (nvs_get_blob(h, "bd_vel", &s_vel, &l) != ESP_OK || l != sizeof(s_vel) || s_vel.n > VEL_N || s_vel.head >= VEL_N)
        memset(&s_vel, 0, sizeof(s_vel));
    nvs_close(h);
}

static void store_save(void)
{
    nvs_handle_t h;
    if (nvs_open(SETTINGS_NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_str(h, "bd_name", s_name);
    nvs_set_u32(h, "bd_appr", s_appr);
    nvs_set_u32(h, "bd_deny", s_deny);
    nvs_set_blob(h, "bd_vel", &s_vel, sizeof(s_vel));
    nvs_commit(h);
    nvs_close(h);
}

static void vel_add(uint32_t seconds)
{
    s_vel.s[s_vel.head] = seconds > 65535 ? 65535 : (uint16_t)seconds;
    s_vel.head = (s_vel.head + 1) % VEL_N;
    if (s_vel.n < VEL_N) s_vel.n++;
}

static uint32_t vel_median(void)
{
    uint16_t a[VEL_N];
    int n = s_vel.n;
    if (!n) return 0;
    memcpy(a, s_vel.s, sizeof(a));  // the first n slots are filled until the ring wraps (then all VEL_N are)
    for (int i = 1; i < n; i++) {    // insertion sort: 16 values at most
        uint16_t v = a[i];
        int j = i - 1;
        for (; j >= 0 && a[j] > v; j--) a[j + 1] = a[j];
        a[j + 1] = v;
    }
    return n % 2 ? a[n / 2] : (a[n / 2 - 1] + a[n / 2]) / 2u;
}

/* ---------- small helpers ---------- */

static void copy_utf8(char *dst, size_t len, const char *src)
{
    size_t n = strlen(src);
    if (n >= len) {
        n = len - 1;
        while (n > 0 && ((unsigned char)src[n] & 0xC0) == 0x80) n--;  // do not cut a character
    }
    memcpy(dst, src, n);
    dst[n] = 0;
}

// like copy_utf8, but a cut text ends in "..." so it reads as cut
static void copy_utf8_dots(char *dst, size_t len, const char *src)
{
    if (strlen(src) < len) {
        strcpy(dst, src);
        return;
    }
    copy_utf8(dst, len - 3, src);
    strcat(dst, "...");
}

// Claude Desktop's lines are markdown: "- **Edit** `main.c`". The watch shows plain text, and the page
// puts its own "- " before each line, so: no leading list marker or heading, no ** or ` , and
// [text](link) -> text. * and _ alone stay (globs, __init__.py).
static void md_plain(char *dst, size_t len, const char *src)
{
    while (*src == ' ' || *src == '\t') src++;
    while (*src == '#') src++;
    if ((src[0] == '-' || src[0] == '*' || src[0] == '+') && src[1] == ' ') src += 2;
    else if (!strncmp(src, "\xe2\x80\xa2 ", 4)) src += 4;  // "• "
    while (*src == ' ') src++;
    size_t o = 0;
    while (*src && o + 1 < len) {
        if (src[0] == '*' && src[1] == '*') { src += 2; continue; }
        if (*src == '`') { src++; continue; }
        if (*src == '[') {  // [text](link): keep the text
            const char *close = strchr(src, ']');
            if (close && close[1] == '(' && strchr(close, ')')) {
                for (const char *p = src + 1; p < close && o + 1 < len; p++) dst[o++] = *p;
                src = strchr(close, ')') + 1;
                continue;
            }
        }
        dst[o++] = *src++;
    }
    dst[o] = 0;
}

static void copy_md_dots(char *dst, size_t len, const char *src)
{
    char plain[400];
    md_plain(plain, sizeof(plain), src);
    copy_utf8_dots(dst, len, plain);
}

static const char *str_of(const cJSON *o, const char *k)
{
    const cJSON *v = cJSON_GetObjectItem(o, k);
    return cJSON_IsString(v) ? v->valuestring : NULL;
}

static void send_json(cJSON *o)
{
    char *s = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (s) {
        ESP_LOGD(TAG, "tx: %.80s", s);
        if (!ble_send_line(s)) ESP_LOGW(TAG, "send failed");
        free(s);
    }
}

static void ack_n(const char *cmd, bool ok, const char *error, double n)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "ack", cmd);
    cJSON_AddBoolToObject(o, "ok", ok);
    cJSON_AddNumberToObject(o, "n", n);
    if (error) cJSON_AddStringToObject(o, "error", error);
    send_json(o);
}

static void ack(const char *cmd, bool ok, const char *error) { ack_n(cmd, ok, error, 0); }

/* ---------- folder push: the Hardware Buddy drop target -> SD card ----------
 * char_begin {name,total} -> file {path,size} -> chunk {d: base64 of 256 bytes} ... ->
 * file_end -> ... -> char_end. Sequential (the desktop waits for each ack), so every
 * chunk goes straight to the file. Saved under /sdcard/ClaudeBuddyFolder/<name>/. */

#define PUSH_ROOT STORAGE_SD_ROOT "/ClaudeBuddyFolder"

static struct {
    bool on;
    char dir[160];
    char name[64];
    FILE *fp;
    uint32_t written;  // bytes of the current file
    int files;
} s_push;
static SemaphoreHandle_t s_push_mux;  // s_push: the rx task writes, buddy_link (NimBLE / UI task) closes

// a plain file or folder name: no path parts, nothing hidden, nothing odd
static bool safe_name(const char *s)
{
    if (!s || !s[0] || s[0] == '.' || strlen(s) > 100) return false;
    for (const char *p = s; *p; p++)
        if (*p == '/' || *p == '\\' || *p == ':' || (unsigned char)*p < 32) return false;
    return !strstr(s, "..");
}

static int b64_val(int c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static int b64_decode(const char *in, uint8_t *out, int cap)  // -1 on bad input
{
    int n = 0, bits = 0;
    uint32_t acc = 0;
    for (; *in && *in != '='; in++) {
        int v = b64_val((unsigned char)*in);
        if (v < 0) return -1;
        acc = acc << 6 | v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (n >= cap) return -1;
            out[n++] = (uint8_t)(acc >> bits);
        }
    }
    return n;
}

// a folder from an earlier push with the same name: its files go first (it is flat:
// only files, no sub-folders), so a half-finished transfer leaves nothing behind
static void clear_dir(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    char p[300];
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        if (snprintf(p, sizeof(p), "%s/%s", dir, e->d_name) >= (int)sizeof(p)) continue;  // never a cut path
        unlink(p);
    }
    closedir(d);
}

static void push_toast(const char *text)
{
    if (bsp_display_lock(500)) {
        ui_toast(text);
        bsp_display_unlock();
    }
}

static void push_end(bool keep_fast)
{
    if (s_push.fp) {
        fclose(s_push.fp);
        s_push.fp = NULL;
    }
    s_push.on = false;
    if (!keep_fast) ble_set_fast(false);
}

static void push_cmd(const char *cmd, const cJSON *j)
{
    // the desktop sends no heartbeat while it pushes a folder: its pieces keep the link
    // "alive" (buddy_linked), otherwise face line 5:BT fell back to ON after 30 s
    s_last_snap_us = esp_timer_get_time();
    if (!strcmp(cmd, "char_begin")) {
        push_end(true);
        const char *name = str_of(j, "name");
        const cJSON *t = cJSON_GetObjectItem(j, "total");
        double total = cJSON_IsNumber(t) ? t->valuedouble : 0;
        if (!storage_mount(VOL_SD)) return ack(cmd, false, "no SD card in the watch");
        storage_info_t si;
        storage_info(VOL_SD, &si);
        if (si.free_bytes < (uint64_t)total + 64 * 1024) return ack(cmd, false, "the SD card is full");
        copy_utf8(s_push.name, sizeof(s_push.name), safe_name(name) ? name : "folder");
        mkdir(PUSH_ROOT, 0775);
        snprintf(s_push.dir, sizeof(s_push.dir), PUSH_ROOT "/%s", s_push.name);
        clear_dir(s_push.dir);
        mkdir(s_push.dir, 0775);
        s_push.on = true;
        s_push.files = 0;
        ble_set_fast(true);  // 256 bytes per round trip: the short interval makes it several times faster
        char t2[96];
        snprintf(t2, sizeof(t2), LV_SYMBOL_DOWNLOAD "  Receiving %s", s_push.name);
        push_toast(t2);
        ESP_LOGI(TAG, "folder push %s: %.0f bytes", s_push.name, total);
        return ack(cmd, true, NULL);
    }
    if (!s_push.on) return ack(cmd, false, "no transfer");
    if (!strcmp(cmd, "file")) {
        const char *path = str_of(j, "path");
        if (s_push.fp) fclose(s_push.fp);
        s_push.fp = NULL;
        if (!safe_name(path)) return ack(cmd, false, "unsafe file name");
        char full[300];
        snprintf(full, sizeof(full), "%s/%s", s_push.dir, path);
        s_push.fp = fopen(full, "wb");
        s_push.written = 0;
        return ack(cmd, s_push.fp != NULL, s_push.fp ? NULL : "cannot create the file");
    }
    if (!strcmp(cmd, "chunk")) {
        uint8_t buf[300];
        const char *d = str_of(j, "d");
        int n = d ? b64_decode(d, buf, sizeof(buf)) : -1;
        if (!s_push.fp || n < 0 || (n && fwrite(buf, 1, n, s_push.fp) != (size_t)n))
            return ack_n(cmd, false, "write failed", s_push.written);
        s_push.written += n;
        static uint32_t chunks;
        if (++chunks % 200 == 0)  // ~50 KB: how the internal RAM holds up during a push
            ESP_LOGD(TAG, "push: internal RAM free %u, min %u, stack left %u",
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)uxTaskGetStackHighWaterMark(NULL));
        return ack_n(cmd, true, NULL, s_push.written);
    }
    if (!strcmp(cmd, "file_end")) {
        bool ok = s_push.fp && fclose(s_push.fp) == 0;
        s_push.fp = NULL;
        if (ok) s_push.files++;
        return ack_n(cmd, ok, ok ? NULL : "close failed", s_push.written);
    }
    if (!strcmp(cmd, "char_end")) {
        char t2[120];
        snprintf(t2, sizeof(t2), LV_SYMBOL_SD_CARD "  Saved: ClaudeBuddyFolder/%s (%d files)", s_push.name, s_push.files);
        ESP_LOGI(TAG, "folder push done: %s, %d files", s_push.name, s_push.files);
        push_end(false);
        push_toast(t2);
        return ack(cmd, true, NULL);
    }
}

/* ---------- commands ---------- */

static void send_status(void)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "ack", "status");
    cJSON_AddBoolToObject(o, "ok", true);
    cJSON_AddNumberToObject(o, "n", 0);  // every ack carries "n" (REFERENCE.md, and the reference firmware)
    cJSON *d = cJSON_AddObjectToObject(o, "data");
    cJSON_AddStringToObject(d, "name", s_name[0] ? s_name : ble_name());
    if (s_owner[0]) cJSON_AddStringToObject(d, "owner", s_owner);
    cJSON_AddBoolToObject(d, "sec", ble_encrypted());
    // Claude Desktop validates every field below (bat: pct mV mA usb, sys: up heap,
    // stats: appr deny vel nap lvl): one missing field and the whole reply is
    // dropped ("No response"), so they are always sent
    power_status_t p = {0};
    bool pw = power_read(&p) == ESP_OK;
    cJSON *b = cJSON_AddObjectToObject(d, "bat");
    cJSON_AddNumberToObject(b, "pct", pw && p.percent >= 0 ? p.percent : 0);
    cJSON_AddNumberToObject(b, "mV", pw ? p.battery_mv : 0);
    cJSON_AddNumberToObject(b, "mA", 0);  // the AXP2101 does not measure the battery current
    cJSON_AddBoolToObject(b, "usb", pw && p.usb_present);
    cJSON *sy = cJSON_AddObjectToObject(d, "sys");
    cJSON_AddNumberToObject(sy, "up", (double)(esp_timer_get_time() / 1000000));
    cJSON_AddNumberToObject(sy, "heap", esp_get_free_heap_size());
    cJSON *st = cJSON_AddObjectToObject(d, "stats");
    cJSON_AddNumberToObject(st, "appr", s_appr);
    cJSON_AddNumberToObject(st, "deny", s_deny);
    cJSON_AddNumberToObject(st, "vel", vel_median());  // median seconds to answer a prompt on the watch
    cJSON_AddNumberToObject(st, "nap", 0);  // desk-pet stats of the reference firmware: not used here
    cJSON_AddNumberToObject(st, "lvl", 0);
    send_json(o);
}

static void handle_cmd(const char *cmd, const cJSON *j)
{
    if (!strcmp(cmd, "status")) {
        send_status();
    } else if (!strcmp(cmd, "name") || !strcmp(cmd, "owner")) {
        const char *n = str_of(j, "name");
        if (n) copy_utf8(!strcmp(cmd, "name") ? s_name : s_owner, sizeof(s_name), n);
        if (n && !strcmp(cmd, "name")) store_save();  // the display name survives a restart
        ack(cmd, n != NULL, n ? NULL : "no name");
    } else if (!strcmp(cmd, "unpair")) {
        ble_forget_bonds();  // the desktop's "Forget": the next pairing shows a new code
        ESP_LOGI(TAG, "bonds erased");
        ack(cmd, true, NULL);
    } else if (!strcmp(cmd, "char_begin") || !strcmp(cmd, "file") || !strcmp(cmd, "chunk") ||
               !strcmp(cmd, "file_end") || !strcmp(cmd, "char_end")) {
        xSemaphoreTake(s_push_mux, portMAX_DELAY);
        push_cmd(cmd, j);  // folder push to the SD card
        xSemaphoreGive(s_push_mux);
    } else {
        ack(cmd, false, "unsupported");
    }
}

/* ---------- heartbeat snapshot ---------- */

static void handle_snapshot(const cJSON *j)
{
    const cJSON *r = cJSON_GetObjectItem(j, "running");
    const cJSON *w = cJSON_GetObjectItem(j, "waiting");
    const cJSON *t = cJSON_GetObjectItem(j, "total");
    const cJSON *tk = cJSON_GetObjectItem(j, "tokens_today");
    const char *m = str_of(j, "msg");
    const cJSON *en = cJSON_GetObjectItem(j, "entries");
    s_running = cJSON_IsNumber(r) ? r->valueint : 0;
    s_waiting = cJSON_IsNumber(w) ? w->valueint : 0;
    s_total = cJSON_IsNumber(t) ? t->valueint : 0;
    s_last_snap_us = esp_timer_get_time();
    {  // one line a minute at DEBUG level: what the heartbeats carry (a Desktop that never sends "prompt"
       // shows here); to see it: esp_log_level_set("buddy", ESP_LOG_DEBUG) and CONFIG_LOG_MAXIMUM_LEVEL_DEBUG
        static int64_t last_log; static int beats, with_prompt;
        beats++;
        if (cJSON_GetObjectItem(j, "prompt")) with_prompt++;
        if (s_last_snap_us - last_log > 60 * 1000000LL) {
            ESP_LOGD(TAG, "heartbeats: %d in the last minute, %d with a prompt; running %d, waiting %d", beats,
                     with_prompt, s_running, s_waiting);
            last_log = s_last_snap_us; beats = with_prompt = 0;
        }
    }
    const cJSON *pr = cJSON_GetObjectItem(j, "prompt");
    const char *id = cJSON_IsObject(pr) ? str_of(pr, "id") : NULL;
    if (id) {
        const char *pt = str_of(pr, "tool");
        int bit = np_bit(pt);
        np_peer_t *peer = bit >= 0 ? np_peer(false) : NULL;
        if (peer && (peer->tools & (1u << bit))) {
            ESP_LOGI(TAG, "this Claude Desktop sends %s prompts: Bluetooth asks for it again", pt);
            peer->tools &= ~(1u << bit);
        }
        if (strcmp(id, s_prompt_id)) {
            s_prompt_at_us = s_last_snap_us;
            // the hook for this tool came just before: that hook's computer is the linked one
            if (pt && s_left_ip && !strcmp(pt, s_left_tool) && s_last_snap_us - s_left_us < PAIR_US) {
                np_learn_ip(np_peer(true), s_left_ip);
            }
        }
        // the hook asks the same question on the watch right now (or answered it a moment ago): no second card
        if (pt && strcmp(id, s_prompt_id) && !strcmp(pt, s_hook_tool) &&
            (s_hook_open || s_last_snap_us - s_hook_end_us < HOOK_SAME_US)) {
            ESP_LOGI(TAG, "prompt %s (%s): the hook asks it on the watch already - not shown twice", id, pt);
            copy_utf8(s_handled_id, sizeof(s_handled_id), id);
        }
        s_wait_first_us = 0;
        s_left_tool[0] = 0;
    } else if (s_waiting > 0) {
        int64_t now = s_last_snap_us;
        if (!s_wait_first_us || now - s_wait_last_us > WAIT_GAP_US) s_wait_first_us = now;
        s_wait_last_us = now;
        int bit = np_bit(s_left_tool);
        // the wait must have begun with that hook (+-PAIR_US): a wait from before is another question, and the hook
        // may have come from another computer (seen 2026-12-12: a Mac's Bash counted for the linked PC)
        if (bit >= 0 && now - s_wait_first_us >= NO_PROMPT_US && now - s_left_us < 60 * 1000000LL &&
            s_wait_first_us > s_left_us - PAIR_US && !np_has(s_left_tool)) {
            np_peer_t *peer = np_peer(true);
            if (peer) {
                peer->tools |= 1u << bit;
                np_learn_ip(peer, s_left_ip);
                ESP_LOGW(TAG, "this Claude Desktop waits for a %s permission but sends no prompt: its hooks ask over "
                         "Wi-Fi", s_left_tool);
            }
            s_left_tool[0] = 0;
        }
    }
    bool dismiss = false, wake = false;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    if (cJSON_IsNumber(tk)) s_tokens_today = tk->valuedouble;
    copy_md_dots(s_msg, sizeof(s_msg), m ? m : "");
    s_n_entries = 0;
    for (int i = 0; cJSON_IsArray(en) && i < cJSON_GetArraySize(en) && s_n_entries < BUDDY_ENTRIES; i++) {
        const cJSON *e = cJSON_GetArrayItem(en, i);
        if (cJSON_IsString(e)) copy_md_dots(s_entries[s_n_entries++], sizeof(s_entries[0]), e->valuestring);
    }
    if (id) {
        if (strcmp(id, s_prompt_id)) {  // a new prompt
            copy_utf8(s_prompt_id, sizeof(s_prompt_id), id);
            const char *t = str_of(pr, "tool"), *h = str_of(pr, "hint");
            copy_utf8(s_prompt_tool, sizeof(s_prompt_tool), t ? t : "a tool");
            copy_utf8(s_prompt_hint, sizeof(s_prompt_hint), h ? h : "");
            wake = true;
            ESP_LOGI(TAG, "prompt from Claude Desktop: %s (%s)", s_prompt_id, s_prompt_tool);
        }
        s_prompt = true;
        dismiss = s_asking && strcmp(s_asking_id, s_prompt_id);  // another prompt replaced ours
    } else {
        s_prompt = false;  // answered on the computer, or the session ended
        s_prompt_id[0] = 0;
        dismiss = s_asking;
    }
    xSemaphoreGive(s_mux);
    if (dismiss) ui_ask_dismiss();
    if (wake || dismiss) xTaskNotifyGive(s_ask_task);
}

static void handle_line(char *line)
{
    ESP_LOGD(TAG, "rx: %.80s", line);
    cJSON *j = cJSON_Parse(line);
    if (!j) {
        ESP_LOGW(TAG, "not JSON (%u bytes)", (unsigned)strlen(line));
        return;
    }
    const char *cmd = str_of(j, "cmd");
    if (cmd) {
        handle_cmd(cmd, j);
    } else if (cJSON_GetObjectItem(j, "evt") || cJSON_GetObjectItem(j, "time")) {
        // turn events are not shown yet; the clock is kept by NTP / the RTC chip
    } else if (cJSON_GetObjectItem(j, "total") || cJSON_GetObjectItem(j, "prompt")) {
        handle_snapshot(j);
    }
    cJSON_Delete(j);
}

static void rx_task(void *arg)
{
    (void)arg;
    char *line = heap_caps_malloc(BUDDY_LINE_MAX, MALLOC_CAP_SPIRAM);
    if (!line) ESP_LOGE(TAG, "no line buffer");
    size_t n = 0;
    bool skip = false;  // the current line is too long: drop it up to its '\n'
    uint8_t buf[256];
    for (;;) {
        size_t got = xStreamBufferReceive(s_rx, buf, sizeof(buf), portMAX_DELAY);
        for (size_t i = 0; i < got && line; i++) {
            char c = (char)buf[i];
            if (c == '\n') {
                if (!skip && n) {
                    line[n] = 0;
                    handle_line(line);
                }
                n = 0;
                skip = false;
            } else if (!skip) {
                if (n < BUDDY_LINE_MAX - 1) {
                    line[n++] = c;
                } else {
                    ESP_LOGW(TAG, "line over %d bytes dropped", BUDDY_LINE_MAX);
                    skip = true;
                    n = 0;
                }
            }
        }
    }
}

/* ---------- permission prompts on the watch ---------- */

static void send_decision(const char *id, bool allow, uint32_t seconds)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "cmd", "permission");
    cJSON_AddStringToObject(o, "id", id);
    cJSON_AddStringToObject(o, "decision", allow ? "once" : "deny");
    send_json(o);
    if (allow) s_appr++;
    else s_deny++;
    vel_add(seconds);
    store_save();
    ESP_LOGI(TAG, "permission %s: %s", id, allow ? "once" : "deny");
}

static void ask_task(void *arg)
{
    (void)arg;
    static const char *const BUTTONS[] = {"Allow", "Deny"};
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        for (;;) {
            char id[64];
            static EXT_RAM_BSS_ATTR char msg[4096 + 160];  // only this task uses it
            xSemaphoreTake(s_mux, portMAX_DELAY);
            bool go = s_prompt && strcmp(s_prompt_id, s_handled_id) && ble_encrypted();
            if (go) {
                strcpy(id, s_prompt_id);
                snprintf(msg, sizeof(msg), "Claude Desktop: allow %s?%s%s", s_prompt_tool, s_prompt_hint[0] ? "\n\n" : "",
                         s_prompt_hint);
                s_asking = true;
                strcpy(s_asking_id, id);
            }
            xSemaphoreGive(s_mux);
            if (!go) break;

            int idx = -1;
            int64_t t0 = esp_timer_get_time();
            ui_ask_result_t r = ui_ask_choice(false, msg, BUTTONS, 2, ASK_TIMEOUT_S, &idx);
            // the question screen switched Wi-Fi to full power (ui_ask.c) for an answer that goes over Wi-Fi;
            // this one goes over Bluetooth: back to power save unless the web server or a queue round needs it
            if (!file_server_running() && !queue_busy()) wifi_mgr_set_performance(false);
            uint32_t took_s = (uint32_t)((esp_timer_get_time() - t0 + 500000) / 1000000);

            xSemaphoreTake(s_mux, portMAX_DELAY);
            s_asking = false;
            bool still = s_prompt && !strcmp(s_prompt_id, id);
            if (r == UI_ASK_OK || r == UI_ASK_TIMEOUT) strcpy(s_handled_id, id);  // not asked again
            xSemaphoreGive(s_mux);

            if (r == UI_ASK_OK && still) send_decision(id, idx == 0, took_s);
            else if (r == UI_ASK_BUSY) vTaskDelay(pdMS_TO_TICKS(2000));  // an MCP question is open: wait for it
            // UI_ASK_CANCELLED: dismissed because the prompt changed or went away; the loop looks again
            ESP_LOGD(TAG, "ask stack left %u", (unsigned)uxTaskGetStackHighWaterMark(NULL));  // measured: 3844 of 6144
        }
    }
}

/* ---------- pairing code on the screen ---------- */

static lv_obj_t *s_code_ov;
static volatile bool s_code_hide;  // hiding the code could not get the display lock: buddy_ui_tick does it

void buddy_ui_tick(void)  // UI task, display lock held
{
    if (s_code_hide && s_code_ov) {
        lv_obj_delete(s_code_ov);
        s_code_ov = NULL;
    }
    s_code_hide = false;
}

void buddy_pairing_code(uint32_t code_plus_1e6)
{
    if (!bsp_display_lock(500)) {
        // e.g. Bluetooth switched off in Settings while the code was shown: the UI task holds the lock
        if (!code_plus_1e6) s_code_hide = true;
        return;
    }
    if (s_code_ov) {
        lv_obj_delete(s_code_ov);
        s_code_ov = NULL;
    }
    if (code_plus_1e6) {
        uint32_t code = code_plus_1e6 - 1000000u;
        ui_screen_on();
        lv_obj_t *o = lv_obj_create(lv_layer_top());
        lv_obj_remove_style_all(o);
        lv_obj_set_size(o, LV_PCT(100), LV_PCT(100));
        lv_obj_set_style_bg_color(o, lv_color_hex(GL_BG), 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_all(o, 24, 0);
        lv_obj_set_style_pad_row(o, 18, 0);
        lv_obj_set_flex_flow(o, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(o, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);  // nothing below reacts
        lv_obj_t *t = lv_label_create(o);
        lv_obj_set_style_text_font(t, glass_font(30), 0);
        lv_obj_set_style_text_color(t, lv_color_hex(GL_TEXT), 0);
        lv_label_set_text(t, LV_SYMBOL_BLUETOOTH "  Pairing");
        lv_obj_t *c = lv_label_create(o);
        lv_obj_set_style_text_font(c, glass_font(64), 0);
        lv_obj_set_style_text_color(c, lv_color_hex(0xe0f4ff), 0);
        lv_label_set_text_fmt(c, "%03u %03u", (unsigned)(code / 1000), (unsigned)(code % 1000));
        lv_obj_t *h = lv_label_create(o);
        lv_obj_set_width(h, LV_PCT(100));
        lv_label_set_long_mode(h, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(h, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(h, glass_font(22), 0);
        lv_obj_set_style_text_color(h, lv_color_hex(GL_TEXT), 0);
        lv_label_set_text(h, "Enter this code on the computer (Claude Desktop, Hardware Buddy).");
        s_code_ov = o;
        lv_display_trigger_activity(NULL);
    }
    bsp_display_unlock();
}

/* ---------- link and setup ---------- */

void buddy_rx(const uint8_t *data, size_t len)
{
    if (s_rx && xStreamBufferSend(s_rx, data, len, 0) != len) ESP_LOGW(TAG, "rx buffer full: bytes dropped");
}

void buddy_link(bool up)
{
    if (up || !s_mux) return;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    bool asking = s_asking;
    s_prompt = false;
    s_prompt_id[0] = 0;
    xSemaphoreGive(s_mux);
    if (s_push_mux) {  // the link is gone: close a half-written file - not while the rx task writes to it
        xSemaphoreTake(s_push_mux, portMAX_DELAY);
        if (s_push.on) push_end(true);
        xSemaphoreGive(s_push_mux);
    }
    s_running = s_waiting = s_total = 0;
    s_last_snap_us = 0;
    if (asking) ui_ask_dismiss();  // the decision could not be sent any more
}

bool buddy_linked(void)
{
    // REFERENCE.md: no snapshot for ~30 s = the connection is dead (keepalive every 10 s)
    return ble_encrypted() && s_last_snap_us && esp_timer_get_time() - s_last_snap_us < 30000000;
}
bool buddy_session_running(void) { return buddy_linked() && s_running > 0; }
bool buddy_prompt_waiting(void) { return buddy_linked() && s_waiting > 0; }
bool buddy_sends_prompts(const char *tool, uint32_t ip)
{
    np_peer_t *peer = np_peer(false);
    if (peer && peer->ip && ip && ip != peer->ip) return false;  // another computer's Desktop: Bluetooth is not its
    if (ip && (!peer || !peer->ip)) {  // the prompt came first (Bash, ~0.2 s before the hook): learn the address
        xSemaphoreTake(s_mux, portMAX_DELAY);
        bool pair = s_prompt && tool && !strcmp(s_prompt_tool, tool) && esp_timer_get_time() - s_prompt_at_us < PAIR_US;
        xSemaphoreGive(s_mux);
        if (pair) np_learn_ip(np_peer(true), ip);
    }
    if (!np_has(tool)) return true;
    // the Bluetooth prompt came first (before the hook): it is on the watch already
    xSemaphoreTake(s_mux, portMAX_DELAY);
    bool there = s_prompt && !strcmp(s_prompt_tool, tool) && strcmp(s_prompt_id, s_handled_id);
    xSemaphoreGive(s_mux);
    return there;
}

void buddy_hook_card(const char *tool, bool open)
{
    if (open) strlcpy(s_hook_tool, tool ? tool : "", sizeof(s_hook_tool));
    else s_hook_end_us = esp_timer_get_time();
    s_hook_open = open;
}

void buddy_left_hook(const char *tool, uint32_t ip)
{
    strlcpy(s_left_tool, tool ? tool : "", sizeof(s_left_tool));
    s_left_us = esp_timer_get_time();
    s_left_ip = ip;
}

void buddy_view(buddy_view_t *v)
{
    memset(v, 0, sizeof(*v));
    v->linked = buddy_linked();
    v->approved = s_appr;
    v->denied = s_deny;
    v->velocity_s = vel_median();
    if (!v->linked || !s_mux) return;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    v->total = s_total;
    v->running = s_running;
    v->waiting = s_waiting;
    v->tokens_today = s_tokens_today;
    strcpy(v->msg, s_msg);
    v->n_entries = s_n_entries;
    memcpy(v->entries, s_entries, sizeof(s_entries));
    xSemaphoreGive(s_mux);
}

void buddy_start(void)
{
    if (s_rx) return;
    store_load();
    s_mux = xSemaphoreCreateMutex();
    s_push_mux = xSemaphoreCreateMutex();
    // the 8 KB receive buffer and both stacks in PSRAM (NVS / SD writes from a PSRAM
    // stack are fine here, see psram_task.c; the tasks are never deleted)
    s_rx = xStreamBufferCreateWithCaps(RX_BUF, 1, MALLOC_CAP_SPIRAM);
    xTaskCreateWithCaps(rx_task, "buddy_rx", 4096, NULL, 4, NULL, MALLOC_CAP_SPIRAM);  // SD writes in a folder push
    xTaskCreateWithCaps(ask_task, "buddy_ask", 3072, NULL, 3, &s_ask_task, MALLOC_CAP_SPIRAM);
}
