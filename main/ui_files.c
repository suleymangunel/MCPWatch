#include "bsp/esp-bsp.h"
#include "psram_task.h"
#include "esp_timer.h"
#include "esp_jpeg_dec.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "ui_files.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

#include "esp_heap_caps.h"
#include "file_server.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "settings.h"
#include "storage.h"
#include "glass_theme.h"
#include "ui_common.h"
#include "wifi_mgr.h"

#define LIST_MAX   200
#define HITS_MAX   100

/* ---------- state ---------- */

static lv_obj_t *s_menu, *s_menu_space;
static bool s_srv_hold;  // this screen holds a server reference
static bool s_srv_bg;    // ... and keeps it running in the background after leaving the screen
static bool s_srv_on;     // the on/off switch on the server screen
static lv_obj_t *s_srv_sw;
static lv_obj_t *s_srv, *s_srv_url, *s_srv_pin, *s_srv_act, *s_srv_hint, *s_srv_wifi_btn;
static lv_obj_t *s_br, *s_br_title, *s_br_path, *s_br_list;
static lv_obj_t *s_det, *s_det_name, *s_det_info, *s_det_col, *s_det_img, *s_det_loading;
static lv_image_dsc_t s_det_dsc;   // BMP preview (RGB565 in PSRAM)
static uint8_t *s_det_pix;
static lv_obj_t *s_txt, *s_txt_title, *s_txt_ta;
static lv_obj_t *s_conf, *s_conf_text, *s_conf_yes, *s_conf_alt;
static lv_obj_t *s_srch, *s_srch_state, *s_srch_list;
static lv_obj_t *s_busy, *s_busy_text, *s_busy_bar, *s_busy_pct;
static lv_obj_t *s_fmtsel, *s_fmtsel_text;
static storage_fmt_mode_t s_fmt_mode;
static storage_sd_layout_t s_lay;

static storage_vol_t s_vol;
static EXT_RAM_BSS_ATTR char s_dir[STORAGE_PATH_MAX];          // full path being browsed
static EXT_RAM_BSS_ATTR char s_sel[STORAGE_PATH_MAX];          // full path of the selected entry
static bool s_sel_is_dir;
static lv_obj_t *s_sel_return;                // screen to show after details/delete
static storage_entry_t *s_entries;            // PSRAM

typedef void (*text_done_cb_t)(const char *text);
static text_done_cb_t s_text_cb;
typedef void (*confirm_cb_t)(void);
static confirm_cb_t s_alt_cb;  // third dialog button (e.g. "BACKGROUND")
static confirm_cb_t s_confirm_cb;
static lv_obj_t *s_confirm_return;

/* ---------- background jobs (format, delete, search) ---------- */

typedef enum { JOB_NONE, JOB_FORMAT, JOB_DELETE, JOB_SEARCH } job_t;
static volatile job_t s_job;
static volatile bool s_job_done, s_job_ok, s_job_nomem;
static char s_job_arg[STORAGE_NAME_MAX];
typedef struct { char path[STORAGE_PATH_MAX]; bool is_dir; uint32_t size; } hit_t;
static hit_t *s_hits;                          // PSRAM
static volatile int s_hit_count;

static void on_hit(const char *path, const storage_entry_t *e, void *ctx)
{
    (void)ctx;
    int i = s_hit_count;
    if (i >= HITS_MAX) return;
    strlcpy(s_hits[i].path, path, sizeof(s_hits[i].path));
    s_hits[i].is_dir = e->is_dir;
    s_hits[i].size = e->size;
    s_hit_count = i + 1;
}

static void job_task(void *arg)
{
    (void)arg;
    bool ok = false;
    switch (s_job) {
    case JOB_FORMAT:
        ok = storage_format_sd(s_fmt_mode);
        break;
    case JOB_DELETE:
        ok = storage_remove(s_sel);
        break;
    case JOB_SEARCH:
        s_hit_count = 0;
        for (int v = VOL_SD; v <= VOL_FLASH; v++) {
            if (storage_mount((storage_vol_t)v)) {
                storage_search(storage_root((storage_vol_t)v), s_job_arg, HITS_MAX - s_hit_count, on_hit, NULL);
            }
        }
        ok = true;
        break;
    default:
        break;
    }
    s_job_ok = ok;
    s_job_done = true;
    psram_task_end();
}

static psram_task_t s_job_task;  // stack in PSRAM, reused (psram_task.c)

static void start_job(job_t j, const char *text)
{
    s_job = j;
    s_job_done = false;
    lv_label_set_text(s_busy_text, text);
    bool pct = j == JOB_FORMAT;
    if (pct) {
        lv_bar_set_value(s_busy_bar, 0, LV_ANIM_OFF);
        lv_label_set_text(s_busy_pct, "0 %");
        lv_obj_remove_flag(s_busy_bar, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_busy_pct, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_busy_bar, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_busy_pct, LV_OBJ_FLAG_HIDDEN);
    }
    go(s_busy, true);
    // stack in PSRAM (psram_task.c): an internal 5-8 KB block could not always be found and
    // the busy screen then waited for ever; a failure still shows "Not enough memory"
    s_job_nomem = false;
    esp_err_t err = psram_task_start(&s_job_task, job_task, "files_job", 6144, 3, NULL);
    if (err != ESP_OK) {
        s_job_nomem = err == ESP_ERR_NO_MEM;  // else: the last job is still ending -> "failed", try again
        s_job_ok = false;
        s_job_done = true;
    }
}

bool ui_files_block_timer(void)
{
    return (s_job == JOB_FORMAT && !s_job_done) || storage_format_progress() >= 0;
}

bool ui_files_keep_awake(void)
{
    return s_srv_hold || (s_job != JOB_NONE && !s_job_done);
}

/* ---------- small helpers ---------- */

static const char *base_name(const char *p)
{
    const char *b = strrchr(p, '/');
    return b ? b + 1 : p;
}

static const char *rel_path(const char *full)
{
    const char *r = full + strlen(storage_root(s_vol));
    return *r ? r : "/";
}

static lv_obj_t *list_button(lv_obj_t *list, const char *icon, const char *text)
{
    lv_obj_t *b = lv_list_add_button(list, icon, text);
    lv_obj_set_style_bg_color(b, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_text_color(b, lv_color_hex(GL_TEXT), 0);
    lv_obj_set_style_radius(b, 14, 0);
    lv_obj_set_style_pad_ver(b, 14, 0);
    lv_obj_t *lbl = lv_obj_get_child(b, -1);
    if (lbl) lv_label_set_long_mode(lbl, LV_LABEL_LONG_DOT);
    return b;
}

static lv_obj_t *wide_button(lv_obj_t *parent, const char *text, uint32_t color, lv_event_cb_t cb)
{
    lv_obj_t *b = pill_button(parent, text, LV_PCT(100), 62);
    lv_obj_set_style_bg_color(b, lv_color_hex(color), 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    return b;
}

static lv_obj_t *make_list(lv_obj_t *scr, int y, int h)
{
    lv_obj_t *l = lv_list_create(scr);
    lv_obj_set_size(l, 380, h);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_set_style_bg_opa(l, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(l, 0, 0);
    lv_obj_set_style_pad_row(l, 6, 0);
    lv_obj_set_scroll_dir(l, LV_DIR_VER);
    return l;
}

static lv_obj_t *top_back(lv_obj_t *scr, lv_event_cb_t cb)
{
    lv_obj_t *b = pill_button(scr, LV_SYMBOL_LEFT, 64, 52);
    lv_obj_align(b, LV_ALIGN_TOP_LEFT, 34, 28);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    return b;
}

/* ---------- menu ---------- */

static void open_browser(storage_vol_t v);
static void on_menu_back(lv_event_t *e) { (void)e; ui_go_desktop(); }

static void refresh_menu(void)
{
    char a[16], b[16], c[16], d[16], line[160];
    storage_info_t sd, fl;
    storage_info(VOL_SD, &sd);
    storage_info(VOL_FLASH, &fl);
    int n = 0;
    if (sd.mounted) {
        storage_human_size(sd.free_bytes, a, sizeof(a));
        storage_human_size(sd.total_bytes, b, sizeof(b));
        n += snprintf(line + n, sizeof(line) - n, "SD card: %s free of %s\n", a, b);
    } else {
        n += snprintf(line + n, sizeof(line) - n, "SD card: not inserted\n");
    }
    if (fl.mounted) {
        storage_human_size(fl.free_bytes, c, sizeof(c));
        storage_human_size(fl.total_bytes, d, sizeof(d));
        snprintf(line + n, sizeof(line) - n, "Watch: %s free of %s", c, d);
    }
    lv_label_set_text(s_menu_space, line);
}

static void update_server(void);
static void on_srv_switch(lv_event_t *e)
{
    s_srv_on = lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED);
    if (s_srv_on && !settings_get_wifi()) {  // the server needs Wi-Fi: Settings shows it on too
        settings_set_wifi(true);
        wifi_mgr_set_enabled(true);
    }
    if (!s_srv_on) s_srv_bg = false;
    update_server();
    refresh_menu();
}

static void on_open_server(lv_event_t *e);
static void on_open_sd(lv_event_t *e) { (void)e; open_browser(VOL_SD); }
static void on_open_flash(lv_event_t *e) { (void)e; open_browser(VOL_FLASH); }
static void ask_text(const char *title, const char *initial, text_done_cb_t cb);
static void ask_confirm(const char *text, const char *yes, confirm_cb_t cb, lv_obj_t *ret);
typedef enum { DLG_WARN, DLG_OK, DLG_ERROR, DLG_INFO } dlg_icon_t;
static void ask_dialog(dlg_icon_t icon, const char *text, const char *yes, confirm_cb_t cb, lv_obj_t *ret);

static void search_entered(const char *q)
{
    if (!*q) { go(s_srch, false); return; }
    strlcpy(s_job_arg, q, sizeof(s_job_arg));
    lv_obj_clean(s_srch_list);
    lv_label_set_text_fmt(s_srch_state, "Searching \"%s\"...", q);
    start_job(JOB_SEARCH, "Searching...");
}
static void on_search(lv_event_t *e) { (void)e; ask_text("Search (text or * ?)", "", search_entered); }

static void do_format(void)
{
    start_job(JOB_FORMAT, s_fmt_mode == SD_FMT_QUICK ? "Quick format...\nDo not remove the card"
                                                     : "Erasing the whole card...\nDo not remove the card");
}

static bool has_other_parts(void)
{
    // other partitions, or free space outside the FAT partition
    return s_lay.has_mbr && s_lay.fat_part &&
           (s_lay.nparts > 1 || s_lay.card_bytes > s_lay.fat_bytes + s_lay.fat_bytes / 10);
}

static void confirm_format(storage_fmt_mode_t mode)
{
    s_fmt_mode = mode;
    char card[16], part[16], t[640];
    storage_human_size(s_lay.card_bytes, card, sizeof(card));
    storage_human_size(s_lay.fat_bytes ? s_lay.fat_bytes : s_lay.card_bytes, part, sizeof(part));
    if (mode == SD_FMT_QUICK) {
        snprintf(t, sizeof(t),
                 "Quick format (FAT partition only)\n"
                 "Partition: %s of the %s card\n\n"
                 "What happens:\n"
                 "1. All files and folders in this FAT partition are erased.\n"
                 "2. Its boot sector, FAT tables and root folder are rewritten (like Windows quick format).\n"
                 "3. %s\n"
                 "4. Takes a few seconds. Do not remove the card.\n"
                 "5. You get a message with the new capacity.\n\n"
                 "This cannot be undone.\nOK = format,  CANCEL = keep the card as it is.",
                 part, card,
                 has_other_parts() ? "The partition table and the other partitions are NOT touched."
                                   : "The partition table is kept.");
    } else {
        snprintf(t, sizeof(t),
                 "Erase whole card\n"
                 "Card: %s, %d partition(s)\n\n"
                 "What happens:\n"
                 "1. The partition table is replaced: ALL partitions on the card are removed%s.\n"
                 "2. One new FAT partition is made over the full %s.\n"
                 "3. Quick write of the tables only; large cards take up to ~1 min. Do not remove the card.\n"
                 "4. You get a message with the new capacity.\n\n"
                 "This cannot be undone.\nOK = erase,  CANCEL = keep the card as it is.",
                 card, s_lay.nparts, s_lay.nparts > 1 ? " (e.g. Raspberry Pi Linux)" : "", card);
    }
    ask_dialog(DLG_WARN, t, "OK", do_format, s_fmtsel_text && has_other_parts() ? s_fmtsel : s_menu);
}

static void on_fmt_quick(lv_event_t *e) { (void)e; confirm_format(SD_FMT_QUICK); }
static void on_fmt_whole(lv_event_t *e) { (void)e; confirm_format(SD_FMT_WHOLE); }
static void on_fmtsel_back(lv_event_t *e) { (void)e; go(s_menu, false); }

static void on_format(lv_event_t *e)
{
    (void)e;
    if (!storage_mount(VOL_SD) || !storage_sd_layout(&s_lay)) {
        ask_dialog(DLG_ERROR, "No SD card found.\n\nInsert a card and try again.", NULL, NULL, s_menu);
        return;
    }
    if (!has_other_parts()) {
        confirm_format(SD_FMT_QUICK);  // single partition: both ways give the same result
        return;
    }
    char card[16], part[16];
    storage_human_size(s_lay.card_bytes, card, sizeof(card));
    storage_human_size(s_lay.fat_bytes, part, sizeof(part));
    lv_label_set_text_fmt(s_fmtsel_text,
                          "This %s card has %d partitions. The watch uses only the %s FAT partition.\n\n"
                          "Quick format: empties only that partition, the others stay (like Windows).\n\n"
                          "Erase whole card: removes all partitions, the watch gets the full %s.",
                          card, s_lay.nparts, part, card);
    go(s_fmtsel, true);
}

static void build_fmtsel(void)
{
    s_fmtsel = new_screen();
    lv_obj_t *col = page(s_fmtsel, "Format SD card", on_fmtsel_back);
    lv_obj_t *c = card(col);
    s_fmtsel_text = small_label(c);
    lv_obj_set_style_text_color(s_fmtsel_text, lv_color_hex(GL_TEXT), 0);
    wide_button(col, LV_SYMBOL_REFRESH "  Quick format", C_ACCENT, on_fmt_quick);
    wide_button(col, LV_SYMBOL_TRASH "  Erase whole card", 0x5a1d1d, on_fmt_whole);
}

static void build_menu(void)
{
    s_menu = new_screen();
    lv_obj_t *col = page(s_menu, "Files", on_menu_back);
    wide_button(col, LV_SYMBOL_WIFI "  File Server", C_ACCENT, on_open_server);
    wide_button(col, LV_SYMBOL_SD_CARD "  SD card", C_CARD, on_open_sd);
    wide_button(col, LV_SYMBOL_DRIVE "  Watch memory", C_CARD, on_open_flash);
    wide_button(col, LV_SYMBOL_EYE_OPEN "  Search", C_CARD, on_search);
    wide_button(col, LV_SYMBOL_TRASH "  Format SD card", 0x3a1414, on_format);
    lv_obj_t *c = card(col);
    s_menu_space = small_label(c);
}

/* ---------- web server ---------- */

static void do_stop_server(void)
{
    if (s_srv_hold) file_server_stop();
    s_srv_hold = false;
    s_srv_bg = false;
    s_srv_on = false;
    file_server_set_files(false);
    refresh_menu();
    go(s_menu, false);
}

// leave the server screen, server keeps running (watch stays awake, screen goes dark)
static void do_server_background(void)
{
    s_srv_bg = true;
    refresh_menu();
    go(s_menu, false);
}

static void ask_dialog_alt(const char *text, const char *yes, confirm_cb_t cb, const char *alt, confirm_cb_t alt_cb,
                           lv_obj_t *ret);

static void on_srv_back(lv_event_t *e)
{
    (void)e;
    if (!s_srv_on || !s_srv_hold) {  // off (or not running yet): just leave
        do_stop_server();
        return;
    }
    char act[96], t[360];
    file_server_activity(act, sizeof(act));
    bool busy = !strncmp(act, "Receiving", 9) || !strncmp(act, "Sending", 7) ||
                strstr(act, "format") || strstr(act, "Erasing");
    snprintf(t, sizeof(t),
             "Stop the file server?%s\n\n"
             "STOP: the browser loses the connection.\n"
             "BACKGROUND: keeps running, the watch stays awake (screen dark). Uses the battery fast.",
             busy ? "\nA transfer is running - STOP cancels it." : "");
    ask_dialog_alt(t, "STOP", do_stop_server, "BACKGROUND", do_server_background, s_srv);
}

static void on_srv_wifi(lv_event_t *e) { (void)e; ui_go_wifi_page(); }

static void release_server(void)
{
    if (s_srv_hold) file_server_stop();
    s_srv_hold = false;
    file_server_set_files(false);
}

static void update_server(void)
{
    wifi_mgr_status_t st;
    wifi_mgr_get_status(&st);
    if (s_srv_on) lv_obj_add_state(s_srv_sw, LV_STATE_CHECKED);
    else lv_obj_remove_state(s_srv_sw, LV_STATE_CHECKED);
    if (!s_srv_on) {
        release_server();
        lv_label_set_text(s_srv_url, "File server is off");
        lv_label_set_text(s_srv_pin, "");
        lv_label_set_text(s_srv_hint, "Switch it on to manage the SD card\nand the watch memory in a browser.");
        lv_label_set_text(s_srv_act, "");
        lv_obj_add_flag(s_srv_wifi_btn, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (st.state != WIFI_MGR_CONNECTED) {
        if (s_srv_hold) file_server_stop();
        s_srv_hold = false;
        file_server_set_files(false);
        lv_label_set_text(s_srv_url, "Not connected");
        lv_label_set_text(s_srv_pin, "");
        lv_label_set_text(s_srv_hint, wifi_mgr_is_enabled()
                                          ? "Waiting for Wi-Fi..."
                                          : "Wi-Fi is off. Turn it on and\nconnect to your network first.");
        lv_label_set_text(s_srv_act, "");
        lv_obj_remove_flag(s_srv_wifi_btn, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (!s_srv_hold) {
        if (!file_server_start()) {
            lv_label_set_text(s_srv_hint, "Server could not start");
            return;
        }
        s_srv_hold = true;
    }
    file_server_set_files(true);
    lv_obj_add_flag(s_srv_wifi_btn, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text_fmt(s_srv_url, "http://%s", st.ip);
    lv_label_set_text_fmt(s_srv_pin, "PIN  %s", file_server_pin());
    lv_label_set_text(s_srv_hint, "Open the address in a browser.\nUser: watch   Password: the PIN\n"
                                  "The watch stays awake while the server runs.");
    char act[96];
    file_server_activity(act, sizeof(act));
    lv_label_set_text(s_srv_act, act);
}

static void on_open_server(lv_event_t *e)
{
    (void)e;
    s_srv_bg = false;  // on its own screen again
    update_server();
    go(s_srv, true);
}

static void build_server(void)
{
    s_srv = new_screen();
    lv_obj_t *col = page(s_srv, "File Server", on_srv_back);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *r = row(col, LV_SYMBOL_DRIVE "  File server");
    s_srv_sw = lv_switch_create(r);
    lv_obj_add_event_cb(s_srv_sw, on_srv_switch, LV_EVENT_VALUE_CHANGED, NULL);
    s_srv_url = lv_label_create(col);
    lv_obj_set_style_text_font(s_srv_url, glass_font(26), 0);
    lv_obj_set_style_text_color(s_srv_url, lv_color_hex(C_ACCENT), 0);
    s_srv_pin = lv_label_create(col);
    lv_obj_set_style_text_font(s_srv_pin, glass_font(48), 0);
    s_srv_hint = small_label(col);
    lv_obj_set_style_text_align(s_srv_hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t *c = card(col);
    s_srv_act = small_label(c);
    lv_obj_set_style_text_color(s_srv_act, lv_color_hex(GL_TEXT), 0);
    s_srv_wifi_btn = wide_button(col, LV_SYMBOL_WIFI "  Wi-Fi settings", C_ACCENT, on_srv_wifi);
}

/* ---------- browser ---------- */

static void load_dir(void);

static void on_br_back(lv_event_t *e)
{
    (void)e;
    if (!strcmp(s_dir, storage_root(s_vol))) {
        refresh_menu();
        go(s_menu, false);
        return;
    }
    char *slash = strrchr(s_dir, '/');  // up one level
    if (slash) *slash = 0;
    load_dir();
}

static void show_details(const char *path, bool is_dir, lv_obj_t *ret);

static void on_entry(lv_event_t *e)
{
    lv_obj_t *b = lv_event_get_target_obj(e);
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    storage_entry_t *en = &s_entries[idx];
    char p[STORAGE_PATH_MAX];
    if (snprintf(p, sizeof(p), "%s/%s", s_dir, en->name) >= (int)sizeof(p)) return;  // path too long: never a cut one
    if (en->is_dir && lv_event_get_code(e) == LV_EVENT_SHORT_CLICKED) {
        strlcpy(s_dir, p, sizeof(s_dir));
        load_dir();
    } else if (!en->is_dir || lv_event_get_code(e) == LV_EVENT_LONG_PRESSED) {
        (void)b;
        show_details(p, en->is_dir, s_br);
    }
}

static void mkdir_entered(const char *name)
{
    if (*name && !strchr(name, '/')) {
        char p[STORAGE_PATH_MAX];
        if (snprintf(p, sizeof(p), "%s/%s", s_dir, name) < (int)sizeof(p)) storage_mkdir(p);  // too long: not created
    }
    load_dir();
    go(s_br, false);
}
static void on_mkdir(lv_event_t *e) { (void)e; ask_text("New folder name", "", mkdir_entered); }

static void load_dir(void)
{
    lv_label_set_text(s_br_title, storage_vol_name(s_vol));
    lv_label_set_text(s_br_path, rel_path(s_dir));
    lv_obj_clean(s_br_list);
    if (!storage_mount(s_vol)) {
        lv_list_add_text(s_br_list, s_vol == VOL_SD ? "No SD card" : "Watch memory not available");
        return;
    }
    int n = storage_list(s_dir, s_entries, LIST_MAX);
    if (n < 0) {
        lv_list_add_text(s_br_list, "Cannot open folder");
        return;
    }
    if (n == 0) lv_list_add_text(s_br_list, "Empty folder");
    for (int i = 0; i < n; i++) {
        char txt[STORAGE_NAME_MAX + 20], sz[16];
        if (s_entries[i].is_dir) {
            snprintf(txt, sizeof(txt), "%s", s_entries[i].name);
        } else {
            storage_human_size(s_entries[i].size, sz, sizeof(sz));
            snprintf(txt, sizeof(txt), "%s   %s", s_entries[i].name, sz);
        }
        lv_obj_t *b = list_button(s_br_list, s_entries[i].is_dir ? LV_SYMBOL_DIRECTORY : LV_SYMBOL_FILE, txt);
        lv_obj_add_event_cb(b, on_entry, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)i);
        lv_obj_add_event_cb(b, on_entry, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)i);
    }
}

static void open_browser(storage_vol_t v)
{
    s_vol = v;
    strlcpy(s_dir, storage_root(v), sizeof(s_dir));
    load_dir();
    go(s_br, true);
}

static void build_browser(void)
{
    s_br = new_screen();
    lv_obj_remove_flag(s_br, LV_OBJ_FLAG_SCROLLABLE);
    top_back(s_br, on_br_back);
    s_br_title = lv_label_create(s_br);
    lv_obj_set_style_text_font(s_br_title, glass_font(26), 0);
    lv_obj_align(s_br_title, LV_ALIGN_TOP_MID, 0, 34);
    lv_obj_t *add = pill_button(s_br, LV_SYMBOL_PLUS, 64, 52);
    lv_obj_align(add, LV_ALIGN_TOP_RIGHT, -34, 28);
    lv_obj_add_event_cb(add, on_mkdir, LV_EVENT_CLICKED, NULL);
    s_br_path = small_label(s_br);
    lv_obj_set_width(s_br_path, 360);
    lv_label_set_long_mode(s_br_path, LV_LABEL_LONG_DOT);
    lv_obj_align(s_br_path, LV_ALIGN_TOP_MID, 0, 84);
    s_br_list = make_list(s_br, 116, 370);
}

/* ---------- details + delete ---------- */

static void on_det_back(lv_event_t *e) { (void)e; go(s_sel_return, false); }
static void do_delete(void) { start_job(JOB_DELETE, s_sel_is_dir ? "Deleting folder..." : "Deleting..."); }
static void on_delete(lv_event_t *e)
{
    (void)e;
    char t[STORAGE_PATH_MAX + 80];
    snprintf(t, sizeof(t), "Delete %s\n\"%s\"?%s", s_sel_is_dir ? "folder" : "file", base_name(s_sel),
             s_sel_is_dir ? "\n\nEverything inside it is deleted too." : "");
    ask_confirm(t, "Delete", do_delete, s_det);
}

/* BMP preview: uncompressed 16/24/32-bit BMP, scaled down (box filter) to fit */
#define PREV_MAX_W 340
#define PREV_MAX_H 420
#define PREV_MAX_FILE (6 * 1024 * 1024)
#define JPEG_MAX_FILE (3 * 1024 * 1024)
#define PSRAM_RESERVE (1024 * 1024)  // left free for Wi-Fi, lwIP, LVGL while a preview decodes

typedef struct { uint8_t *pix; int w, h; } prev_out_t;  // RGB565, PSRAM
// background decode state (see prev_task below)
static psram_task_t s_prev_task;
static char s_prev_path[STORAGE_PATH_MAX];
static uint32_t s_prev_gen;   // changed under the display lock
static bool s_prev_running;   // the task works (under the display lock)

static bool psram_fits(size_t need)
{
    size_t big = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    if (big >= need + PSRAM_RESERVE) return true;
    ESP_LOGW("files", "preview skipped: needs %u KB + 1 MB reserve, largest PSRAM block %u KB",
             (unsigned)(need / 1024), (unsigned)(big / 1024));
    return false;
}

static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t rd16(const uint8_t *p) { return p[0] | p[1] << 8; }

static bool is_bmp(const char *path)
{
    const char *dot = strrchr(path, '.');
    return dot && !strcasecmp(dot, ".bmp");
}

static void free_preview(void)
{
    s_prev_gen++;          // a decode still running is now stale
    s_prev_path[0] = 0;
    if (s_det_loading) lv_obj_add_flag(s_det_loading, LV_OBJ_FLAG_HIDDEN);
    if (s_det_img) {
        lv_image_set_src(s_det_img, NULL);
        lv_obj_add_flag(s_det_img, LV_OBJ_FLAG_HIDDEN);
    }
    free(s_det_pix);
    s_det_pix = NULL;
}

static bool decode_bmp(const char *path, prev_out_t *o)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    // the whole file goes to PSRAM: only when it leaves the others room (Wi-Fi, lwIP, LVGL)
    uint8_t *d = (n > 54 && n < PREV_MAX_FILE && psram_fits(n + PREV_MAX_W * PREV_MAX_H * 2))
                     ? heap_caps_malloc(n, MALLOC_CAP_SPIRAM) : NULL;
    bool ok = d && fread(d, 1, n, f) == (size_t)n;
    fclose(f);
    if (!ok || d[0] != 'B' || d[1] != 'M') { free(d); return false; }
    uint32_t off = rd32(d + 10);
    int32_t w = (int32_t)rd32(d + 18), h = (int32_t)rd32(d + 22);
    int bpp = rd16(d + 28), comp = (int)rd32(d + 30);
    bool top_down = h < 0;
    if (top_down) h = -h;
    // 0 = plain; 3 = bit fields (16-bit RGB565 / 32-bit BGRA as written by most tools)
    if (w <= 0 || h <= 0 || (bpp != 16 && bpp != 24 && bpp != 32) || (comp != 0 && comp != 3)) { free(d); return false; }
    int row = ((w * bpp + 31) / 32) * 4;
    if (off + (uint64_t)row * h > (uint64_t)n) { free(d); return false; }
    // target size: fit PREV_MAX_W x PREV_MAX_H, never enlarge
    float sc = 1.0f;
    if (w > PREV_MAX_W) sc = (float)w / PREV_MAX_W;
    if (h / sc > PREV_MAX_H) sc = (float)h / PREV_MAX_H;
    int tw = (int)(w / sc), th = (int)(h / sc);
    if (tw < 1) tw = 1;
    if (th < 1) th = 1;
    uint8_t *pix = heap_caps_malloc(tw * th * 2, MALLOC_CAP_SPIRAM);
    if (!pix) { free(d); return false; }
    for (int ty = 0; ty < th; ty++) {
        int y0 = (int)(ty * sc), y1 = (int)((ty + 1) * sc);
        if (y1 <= y0) y1 = y0 + 1;
        if (y1 > h) y1 = h;
        for (int tx = 0; tx < tw; tx++) {
            int x0 = (int)(tx * sc), x1 = (int)((tx + 1) * sc);
            if (x1 <= x0) x1 = x0 + 1;
            if (x1 > w) x1 = w;
            uint32_t r = 0, g = 0, b = 0, cnt = 0;
            for (int y = y0; y < y1; y++) {
                const uint8_t *src = d + off + (top_down ? y : h - 1 - y) * row;
                for (int x = x0; x < x1; x++, cnt++) {
                    if (bpp == 16) {
                        uint16_t v = rd16(src + x * 2);
                        r += ((v >> 11) & 31) * 255 / 31; g += ((v >> 5) & 63) * 255 / 63; b += (v & 31) * 255 / 31;
                    } else {
                        const uint8_t *p = src + x * (bpp / 8);
                        b += p[0]; g += p[1]; r += p[2];
                    }
                }
            }
            r /= cnt; g /= cnt; b /= cnt;
            uint16_t px = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
            pix[(ty * tw + tx) * 2] = px & 0xff;
            pix[(ty * tw + tx) * 2 + 1] = px >> 8;
        }
    }
    free(d);
    o->pix = pix;
    o->w = tw;
    o->h = th;
    return true;
}

/* JPEG preview: baseline JPEG (esp_new_jpeg, already used to encode the MCP screenshot).
   The decoder scales down while decoding (to multiples of 8, at most 1/8); a box filter
   then brings it to the preview size. Progressive JPEGs are not supported: no preview. */
static bool is_jpg(const char *path)
{
    const char *dot = strrchr(path, '.');
    return dot && (!strcasecmp(dot, ".jpg") || !strcasecmp(dot, ".jpeg"));
}

static int up8(int v) { return (v + 7) & ~7; }

// A one-channel (grayscale) JPEG is decoded in 8x8 blocks whatever its sampling factor
// says (one component = a non-interleaved scan). Some programs write 2x2 there, and the
// decoder then mis-reads the picture (Faraday.jpg, 2026-12-02): set it to 1x1 in our
// copy of the file.
static void fix_gray_sampling(uint8_t *d, long n)
{
    long i = 2;
    while (i + 9 < n && d[i] == 0xFF) {
        uint8_t m = d[i + 1];
        int len = d[i + 2] << 8 | d[i + 3];
        if (m == 0xC0 || m == 0xC1 || m == 0xC2) {  // start of frame
            if (d[i + 9] == 1 && i + 11 < n && d[i + 11] != 0x11) {
                ESP_LOGI("files", "JPEG: grayscale with sampling 0x%02x, read as 1x1", d[i + 11]);
                d[i + 11] = 0x11;
            }
            return;
        }
        if (m == 0xD8 || (m >= 0xD0 && m <= 0xD7)) { i += 2; continue; }
        i += 2 + len;
    }
}

static bool decode_jpeg(const char *path, prev_out_t *o)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    // at most 3 MB, and only when PSRAM keeps a reserve for the others (Wi-Fi, lwIP, LVGL)
    uint8_t *d = (n > 4 && n <= JPEG_MAX_FILE && psram_fits(n + 512 * 1024)) ? heap_caps_malloc(n, MALLOC_CAP_SPIRAM)
                                                                            : NULL;
    bool ok = d && fread(d, 1, n, f) == (size_t)n;
    fclose(f);
    if (!ok) { free(d); return false; }
    fix_gray_sampling(d, n);
    int64_t t0 = esp_timer_get_time();
    jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG();
    cfg.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
    jpeg_dec_handle_t dec = NULL;
    jpeg_dec_io_t io = {.inbuf = d, .inbuf_len = (int)n};
    jpeg_dec_header_info_t hi = {0};
    if (jpeg_dec_open(&cfg, &dec) != JPEG_ERR_OK || jpeg_dec_parse_header(dec, &io, &hi) != JPEG_ERR_OK ||
        !hi.width || !hi.height) {
        if (dec) jpeg_dec_close(dec);
        free(d);
        ESP_LOGW("files", "JPEG preview: header not supported (progressive?)");
        return false;
    }
    jpeg_dec_close(dec);
    int w = hi.width, h = hi.height;
    // final size: fit PREV_MAX_W x PREV_MAX_H, never enlarge
    float sc = 1.0f;
    if (w > PREV_MAX_W) sc = (float)w / PREV_MAX_W;
    if (h / sc > PREV_MAX_H) sc = (float)h / PREV_MAX_H;
    int tw = (int)(w / sc), th = (int)(h / sc);
    if (tw < 1) tw = 1;
    if (th < 1) th = 1;
    // decode size: scaled in the decoder when the picture is bigger than the preview
    int dw = w, dh = h;
    if (sc > 1.0f && w >= 16 && h >= 16) {
        dw = up8(tw > (w + 7) / 8 ? tw : (w + 7) / 8);
        dh = up8(th > (h + 7) / 8 ? th : (h + 7) / 8);
        if (dw > w || dh > h) dw = w, dh = h;  // tiny: no decoder scaling
        else cfg.scale = (jpeg_resolution_t){.width = dw, .height = dh};
    }
    io = (jpeg_dec_io_t){.inbuf = d, .inbuf_len = (int)n};
    int outlen = 0;
    uint8_t *pix = NULL;
    ok = jpeg_dec_open(&cfg, &dec) == JPEG_ERR_OK && jpeg_dec_parse_header(dec, &io, &hi) == JPEG_ERR_OK &&
         jpeg_dec_get_outbuf_len(dec, &outlen) == JPEG_ERR_OK && outlen > 0 && psram_fits(outlen) &&
         (pix = heap_caps_aligned_alloc(16, outlen, MALLOC_CAP_SPIRAM)) != NULL;
    if (ok) {
        io.outbuf = pix;
        ok = jpeg_dec_process(dec, &io) == JPEG_ERR_OK;
    }
    if (dec) jpeg_dec_close(dec);
    free(d);
    if (!ok) {
        heap_caps_free(pix);
        ESP_LOGW("files", "JPEG preview: decode failed");
        return false;
    }
    if (cfg.scale.width) { dw = cfg.scale.width; dh = cfg.scale.height; }
    // box filter dw x dh -> tw x th (RGB565 little-endian in and out)
    uint8_t *small = heap_caps_malloc(tw * th * 2, MALLOC_CAP_SPIRAM);
    if (!small) { heap_caps_free(pix); return false; }
    float fx = (float)dw / tw, fy = (float)dh / th;
    const uint16_t *src = (const uint16_t *)pix;
    uint16_t *dst = (uint16_t *)small;
    for (int ty = 0; ty < th; ty++) {
        int y0 = (int)(ty * fy), y1 = (int)((ty + 1) * fy);
        if (y1 <= y0) y1 = y0 + 1;
        if (y1 > dh) y1 = dh;
        for (int tx = 0; tx < tw; tx++) {
            int x0 = (int)(tx * fx), x1 = (int)((tx + 1) * fx);
            if (x1 <= x0) x1 = x0 + 1;
            if (x1 > dw) x1 = dw;
            uint32_t r = 0, g = 0, b = 0, cnt = 0;
            for (int y = y0; y < y1; y++)
                for (int x = x0; x < x1; x++, cnt++) {
                    uint16_t v = src[y * dw + x];
                    r += v >> 11; g += (v >> 5) & 63; b += v & 31;
                }
            dst[ty * tw + tx] = (uint16_t)(((r / cnt) << 11) | ((g / cnt) << 5) | (b / cnt));
        }
    }
    heap_caps_free(pix);
    ESP_LOGI("files", "JPEG preview %dx%d -> %dx%d -> %dx%d in %lld ms", w, h, dw, dh, tw, th,
             (long long)((esp_timer_get_time() - t0) / 1000));
    o->pix = small;
    o->w = tw;
    o->h = th;
    return true;
}

/* The picture is decoded by a background task (psram_task): the LVGL task, which runs
   show_details() with the display locked, froze for up to ~0.8 s on a big photo. The
   details screen opens at once with "Loading..."; the task swaps the picture in under the
   display lock. A newer request (another file, or leaving the screen) makes the result
   stale: it is dropped, and the task decodes the newest file if one is waiting. */

static void set_preview(prev_out_t *o)  // display lock held
{
    free(s_det_pix);
    s_det_pix = o->pix;
    memset(&s_det_dsc, 0, sizeof(s_det_dsc));
    s_det_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    s_det_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    s_det_dsc.header.w = o->w;
    s_det_dsc.header.h = o->h;
    s_det_dsc.header.stride = o->w * 2;
    s_det_dsc.data_size = o->w * o->h * 2;
    s_det_dsc.data = s_det_pix;
    // the source was set to NULL in free_preview(), so the new pixels are picked up
    lv_image_set_src(s_det_img, &s_det_dsc);
    lv_obj_remove_flag(s_det_img, LV_OBJ_FLAG_HIDDEN);
}

static void prev_task(void *arg)
{
    (void)arg;
    for (;;) {
        bsp_display_lock(0);
        uint32_t gen = s_prev_gen;
        char path[STORAGE_PATH_MAX];
        strlcpy(path, s_prev_path, sizeof(path));
        bsp_display_unlock();
        prev_out_t o = {0};
        bool ok = path[0] && (is_jpg(path) ? decode_jpeg(path, &o) : decode_bmp(path, &o));
        bsp_display_lock(0);
        if (gen == s_prev_gen) {  // still the file on the screen
            if (ok) {
                set_preview(&o);
                lv_obj_add_flag(s_det_loading, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_label_set_text(s_det_loading, "No preview (format or size not supported)");
            }
            s_prev_running = false;
            bsp_display_unlock();
            break;
        }
        free(o.pix);  // stale: another file was opened meanwhile, or the screen was left
        if (!s_prev_path[0]) {  // nothing waits
            s_prev_running = false;
            bsp_display_unlock();
            break;
        }
        bsp_display_unlock();  // decode the newest request
    }
    psram_task_end();
}

static void request_preview(const char *path)  // display lock held (LVGL task)
{
    s_prev_gen++;
    strlcpy(s_prev_path, path, sizeof(s_prev_path));
    lv_label_set_text(s_det_loading, "Loading...");
    lv_obj_remove_flag(s_det_loading, LV_OBJ_FLAG_HIDDEN);
    if (s_prev_running) return;  // the running task picks the newest path up
    s_prev_running = true;
    esp_err_t err = psram_task_start(&s_prev_task, prev_task, "preview", 6144, 3, NULL);
    if (err != ESP_OK) {
        s_prev_running = false;
        lv_label_set_text(s_det_loading, err == ESP_ERR_NO_MEM ? "No preview (not enough memory)" : "No preview (busy, try again)");
    }
}

static void show_details(const char *path, bool is_dir, lv_obj_t *ret)
{
    free_preview();
    if (!is_dir && (is_bmp(path) || is_jpg(path))) request_preview(path);  // picture on top, decoded in the background
    lv_obj_scroll_to_y(s_det_col, 0, LV_ANIM_OFF);
    strlcpy(s_sel, path, sizeof(s_sel));
    s_sel_is_dir = is_dir;
    s_sel_return = ret;
    lv_label_set_text(s_det_name, base_name(path));
    struct stat st;
    char sz[16] = "-", when[32] = "-";
    if (stat(path, &st) == 0) {
        if (!is_dir) storage_human_size(st.st_size, sz, sizeof(sz));
        struct tm t;
        localtime_r(&st.st_mtime, &t);
        if (st.st_mtime > 0) strftime(when, sizeof(when), "%d.%m.%Y %H:%M", &t);
    }
    const char *vol = !strncmp(path, STORAGE_SD_ROOT, strlen(STORAGE_SD_ROOT)) ? "SD card" : "Watch";
    lv_label_set_text_fmt(s_det_info, "Type:  %s\nSize:  %s\nModified:  %s\nOn:  %s\nPath:  %s",
                          is_dir ? "folder" : "file", sz, when, vol,
                          strchr(path + 1, '/') ? strchr(path + 1, '/') : "/");
    go(s_det, true);
}

static void build_details(void)
{
    s_det = new_screen();
    lv_obj_t *col = page(s_det, "Details", on_det_back);
    s_det_col = col;
    // BMP files: their picture first (framed), the details and Delete below it
    s_det_img = lv_image_create(col);
    lv_obj_set_style_border_width(s_det_img, 2, 0);
    lv_obj_set_style_border_color(s_det_img, lv_color_hex(GL_MARK), 0);
    lv_obj_set_style_border_post(s_det_img, true, 0);
    lv_obj_add_flag(s_det_img, LV_OBJ_FLAG_HIDDEN);
    s_det_loading = small_label(col);
    lv_obj_add_flag(s_det_loading, LV_OBJ_FLAG_HIDDEN);
    s_det_name = lv_label_create(col);
    lv_obj_set_width(s_det_name, LV_PCT(100));
    lv_label_set_long_mode(s_det_name, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(s_det_name, glass_font(24), 0);
    lv_obj_t *c = card(col);
    s_det_info = small_label(c);
    lv_obj_set_style_text_color(s_det_info, lv_color_hex(GL_TEXT), 0);
    wide_button(col, LV_SYMBOL_TRASH "  Delete", 0x5a1d1d, on_delete);
}

/* ---------- search results ---------- */

static void on_hit_click(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    show_details(s_hits[i].path, s_hits[i].is_dir, s_srch);
}

static void on_srch_back(lv_event_t *e) { (void)e; refresh_menu(); go(s_menu, false); }
static void on_srch_again(lv_event_t *e) { (void)e; ask_text("Search (text or * ?)", s_job_arg, search_entered); }

static void show_search_results(void)
{
    lv_obj_clean(s_srch_list);
    int n = s_hit_count;
    lv_label_set_text_fmt(s_srch_state, "\"%s\": %d found%s", s_job_arg, n, n >= HITS_MAX ? " (first 100)" : "");
    for (int i = 0; i < n; i++) {
        bool sd = !strncmp(s_hits[i].path, STORAGE_SD_ROOT, strlen(STORAGE_SD_ROOT));
        const char *rel = strchr(s_hits[i].path + 1, '/');
        char txt[STORAGE_PATH_MAX + 8];
        snprintf(txt, sizeof(txt), "%s%s", sd ? "SD" : "W", rel ? rel : "/");
        lv_obj_t *b = list_button(s_srch_list, s_hits[i].is_dir ? LV_SYMBOL_DIRECTORY : LV_SYMBOL_FILE, txt);
        lv_obj_add_event_cb(b, on_hit_click, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    go(s_srch, false);
}

static void build_search(void)
{
    s_srch = new_screen();
    lv_obj_remove_flag(s_srch, LV_OBJ_FLAG_SCROLLABLE);
    top_back(s_srch, on_srch_back);
    lv_obj_t *t = lv_label_create(s_srch);
    lv_label_set_text(t, "Search");
    lv_obj_set_style_text_font(t, glass_font(26), 0);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 34);
    lv_obj_t *again = pill_button(s_srch, LV_SYMBOL_EDIT, 64, 52);
    lv_obj_align(again, LV_ALIGN_TOP_RIGHT, -34, 28);
    lv_obj_add_event_cb(again, on_srch_again, LV_EVENT_CLICKED, NULL);
    s_srch_state = small_label(s_srch);
    lv_obj_set_width(s_srch_state, 360);
    lv_obj_align(s_srch_state, LV_ALIGN_TOP_MID, 0, 84);
    s_srch_list = make_list(s_srch, 116, 370);
}

/* ---------- text input ---------- */

static void on_txt_kb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_READY && s_text_cb) {
        s_text_cb(lv_textarea_get_text(s_txt_ta));
    } else if (c == LV_EVENT_CANCEL) {
        if (s_text_cb) s_text_cb("");
    }
}

static void ask_text(const char *title, const char *initial, text_done_cb_t cb)
{
    s_text_cb = cb;
    lv_label_set_text(s_txt_title, title);
    lv_textarea_set_text(s_txt_ta, initial);
    go(s_txt, true);
}

static void build_text(void)
{
    s_txt = new_screen();
    lv_obj_remove_flag(s_txt, LV_OBJ_FLAG_SCROLLABLE);
    s_txt_title = lv_label_create(s_txt);
    lv_obj_set_style_text_font(s_txt_title, glass_font(24), 0);
    lv_obj_align(s_txt_title, LV_ALIGN_TOP_MID, 0, 30);
    s_txt_ta = lv_textarea_create(s_txt);
    lv_textarea_set_one_line(s_txt_ta, true);
    lv_obj_set_width(s_txt_ta, 360);
    lv_obj_align(s_txt_ta, LV_ALIGN_TOP_MID, 0, 72);
    lv_obj_t *kb = lv_keyboard_create(s_txt);
    lv_obj_set_size(kb, 410, 300);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(kb, s_txt_ta);
    lv_obj_add_event_cb(kb, on_txt_kb, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(kb, on_txt_kb, LV_EVENT_CANCEL, NULL);
}

/* ---------- dialog: confirm (OK / CANCEL) or message (OK) ---------- */

static lv_obj_t *s_conf_icon, *s_conf_no, *s_conf_box;

static void on_conf_no(lv_event_t *e) { (void)e; go(s_confirm_return, false); }
static void on_conf_alt(lv_event_t *e)
{
    (void)e;
    if (s_alt_cb) s_alt_cb();
}
static void on_conf_yes(lv_event_t *e)
{
    (void)e;
    if (s_confirm_cb) s_confirm_cb();
}

// yes == NULL: message only, a single OK button that goes back to `ret`
static void ask_dialog(dlg_icon_t icon, const char *text, const char *yes, confirm_cb_t cb, lv_obj_t *ret)
{
    static const char *glyph[] = {LV_SYMBOL_WARNING, LV_SYMBOL_OK, LV_SYMBOL_CLOSE, LV_SYMBOL_SD_CARD};
    static const uint32_t color[] = {C_WARN, C_GOOD, C_BAD, C_ACCENT};
    s_confirm_cb = cb;
    s_confirm_return = ret;
    s_alt_cb = NULL;
    lv_obj_add_flag(s_conf_alt, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_height(s_conf_box, 280);
    lv_obj_set_size(s_conf_yes, 150, 60);
    lv_obj_align(s_conf_yes, LV_ALIGN_BOTTOM_MID, 84, -54);
    lv_obj_set_size(s_conf_no, 150, 60);
    lv_label_set_text(s_conf_icon, glyph[icon]);
    lv_obj_set_style_text_color(s_conf_icon, lv_color_hex(color[icon]), 0);
    lv_label_set_text(s_conf_text, text);
    lv_obj_scroll_to_y(s_conf_box, 0, LV_ANIM_OFF);
    if (yes) {
        lv_obj_remove_flag(s_conf_yes, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(lv_obj_get_child(s_conf_yes, 0), yes);
        lv_label_set_text(lv_obj_get_child(s_conf_no, 0), "CANCEL");
        lv_obj_align(s_conf_no, LV_ALIGN_BOTTOM_MID, -84, -54);
    } else {
        lv_obj_add_flag(s_conf_yes, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(lv_obj_get_child(s_conf_no, 0), "OK");
        lv_obj_align(s_conf_no, LV_ALIGN_BOTTOM_MID, 0, -54);
    }
    go(s_conf, true);
}

static void ask_confirm(const char *text, const char *yes, confirm_cb_t cb, lv_obj_t *ret)
{
    ask_dialog(yes ? DLG_WARN : DLG_INFO, text, yes, cb, ret);
}

// three choices stacked: yes (red), alt (blue), CANCEL
static void ask_dialog_alt(const char *text, const char *yes, confirm_cb_t cb, const char *alt, confirm_cb_t alt_cb,
                           lv_obj_t *ret)
{
    ask_dialog(DLG_WARN, text, yes, cb, ret);
    s_alt_cb = alt_cb;
    lv_obj_set_height(s_conf_box, 150);
    lv_label_set_text(lv_obj_get_child(s_conf_alt, 0), alt);
    lv_obj_remove_flag(s_conf_alt, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_size(s_conf_yes, 280, 54);
    lv_obj_set_size(s_conf_alt, 280, 54);
    lv_obj_set_size(s_conf_no, 280, 54);
    lv_obj_align(s_conf_yes, LV_ALIGN_BOTTOM_MID, 0, -176);  // stacked, clear of the rounded corners
    lv_obj_align(s_conf_alt, LV_ALIGN_BOTTOM_MID, 0, -114);
    lv_obj_align(s_conf_no, LV_ALIGN_BOTTOM_MID, 0, -52);
}


static void build_confirm(void)
{
    s_conf = new_screen();
    lv_obj_remove_flag(s_conf, LV_OBJ_FLAG_SCROLLABLE);
    s_conf_icon = lv_label_create(s_conf);
    lv_obj_set_style_text_font(s_conf_icon, glass_font(48), 0);
    lv_obj_align(s_conf_icon, LV_ALIGN_TOP_MID, 0, 28);
    // text area scrolls if a message is long
    s_conf_box = lv_obj_create(s_conf);
    lv_obj_remove_style_all(s_conf_box);
    lv_obj_set_size(s_conf_box, 350, 280);
    lv_obj_align(s_conf_box, LV_ALIGN_TOP_MID, 0, 92);
    lv_obj_set_scroll_dir(s_conf_box, LV_DIR_VER);
    s_conf_text = lv_label_create(s_conf_box);
    lv_obj_set_width(s_conf_text, 350);
    lv_label_set_long_mode(s_conf_text, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(s_conf_text, glass_font(20), 0);
    s_conf_no = pill_button(s_conf, "CANCEL", 150, 60);
    lv_obj_add_event_cb(s_conf_no, on_conf_no, LV_EVENT_CLICKED, NULL);
    s_conf_yes = pill_button(s_conf, "OK", 150, 60);
    lv_obj_set_style_bg_color(s_conf_yes, lv_color_hex(C_BAD), 0);
    lv_obj_align(s_conf_yes, LV_ALIGN_BOTTOM_MID, 84, -54);
    lv_obj_add_event_cb(s_conf_yes, on_conf_yes, LV_EVENT_CLICKED, NULL);
    s_conf_alt = pill_button(s_conf, "", 280, 54);
    lv_obj_set_style_bg_color(s_conf_alt, lv_color_hex(C_ACCENT), 0);
    lv_obj_add_event_cb(s_conf_alt, on_conf_alt, LV_EVENT_CLICKED, NULL);
    lv_obj_add_flag(s_conf_alt, LV_OBJ_FLAG_HIDDEN);
}

/* ---------- busy screen ---------- */

static void build_busy(void)
{
    s_busy = new_screen();
    lv_obj_remove_flag(s_busy, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *sp = lv_spinner_create(s_busy);
    lv_obj_set_size(sp, 90, 90);
    lv_obj_align(sp, LV_ALIGN_CENTER, 0, -50);
    s_busy_text = lv_label_create(s_busy);
    lv_obj_set_width(s_busy_text, 340);
    lv_obj_set_style_text_align(s_busy_text, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_busy_text, LV_ALIGN_CENTER, 0, 60);
    s_busy_bar = lv_bar_create(s_busy);
    lv_obj_set_size(s_busy_bar, 300, 18);
    lv_bar_set_range(s_busy_bar, 0, 100);
    lv_obj_set_style_bg_color(s_busy_bar, lv_color_hex(0x2c2c2e), 0);
    lv_obj_set_style_bg_color(s_busy_bar, lv_color_hex(C_ACCENT), LV_PART_INDICATOR);
    lv_obj_align(s_busy_bar, LV_ALIGN_CENTER, 0, 130);
    s_busy_pct = lv_label_create(s_busy);
    lv_obj_set_style_text_font(s_busy_pct, glass_font(26), 0);
    lv_obj_align(s_busy_pct, LV_ALIGN_CENTER, 0, 170);
    lv_obj_add_flag(s_busy_bar, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_busy_pct, LV_OBJ_FLAG_HIDDEN);
}

static void finish_job(void)
{
    job_t j = s_job;
    s_job = JOB_NONE;
    if (s_job_nomem) {
        ask_dialog(DLG_ERROR, "Not enough memory right now.\n\nNothing was changed. Try again in a moment.", NULL, NULL,
                   j == JOB_DELETE ? s_sel_return : s_menu);
        if (j == JOB_FORMAT) refresh_menu();
        return;
    }
    switch (j) {
    case JOB_FORMAT:
        refresh_menu();
        if (s_job_ok) {
            storage_info_t in;
            storage_info(VOL_SD, &in);
            char tot[16], fr[16], t[360];
            storage_human_size(in.total_bytes, tot, sizeof(tot));
            storage_human_size(in.free_bytes, fr, sizeof(fr));
            if (s_fmt_mode == SD_FMT_QUICK && has_other_parts()) {
                char card[16];
                storage_human_size(s_lay.card_bytes, card, sizeof(card));
                snprintf(t, sizeof(t),
                         "SD card formatted (quick).\n\nCapacity: %s\nFree: %s\n\n"
                         "This is the FAT partition of the %s card; the rest is in the other "
                         "partition(s). To use the full card choose \"Erase whole card\".",
                         tot, fr, card);
            } else {
                snprintf(t, sizeof(t), "SD card formatted.\n\nCapacity: %s\nFree: %s", tot, fr);
            }
            ask_dialog(DLG_OK, t, NULL, NULL, s_menu);
        } else {
            ask_dialog(DLG_ERROR, "Format failed.\n\nThe card may be write-protected or damaged.", NULL, NULL, s_menu);
        }
        break;
    case JOB_DELETE:
        if (!s_job_ok) {
            ask_dialog(DLG_ERROR, "Delete failed.", NULL, NULL, s_sel_return);
        } else if (s_sel_return == s_srch) {
            // drop the hit from the results and show them again
            search_entered(s_job_arg);
        } else {
            load_dir();
            go(s_br, false);
        }
        break;
    case JOB_SEARCH:
        show_search_results();
        break;
    default:
        break;
    }
}

/* ---------- public ---------- */

void ui_files_build(void)
{
    s_entries = heap_caps_malloc(sizeof(storage_entry_t) * LIST_MAX, MALLOC_CAP_SPIRAM);
    s_hits = heap_caps_malloc(sizeof(hit_t) * HITS_MAX, MALLOC_CAP_SPIRAM);
    build_menu();
    build_server();
    build_browser();
    build_details();
    build_search();
    build_text();
    build_confirm();
    build_busy();
    build_fmtsel();
    swipe_back(s_fmtsel, s_menu);
    swipe_back(s_srch, s_menu);
}

void ui_files_open(void)
{
    storage_mount(VOL_FLASH);
    refresh_menu();
    go(s_menu, true);
}

void ui_files_tick(lv_obj_t *act)
{
    static uint32_t n;
    n++;
    if (s_job != JOB_NONE && s_job_done) {
        lv_bar_set_value(s_busy_bar, 100, LV_ANIM_OFF);
        lv_label_set_text(s_busy_pct, "100 %");
        finish_job();
        return;
    }
    if (s_job == JOB_FORMAT && act == s_busy) {
        int p = storage_format_progress();
        if (p >= 0) {
            lv_bar_set_value(s_busy_bar, p, LV_ANIM_ON);
            lv_label_set_text_fmt(s_busy_pct, "%d %%", p);
        }
    }
    if (act == s_srv && n % 3 == 0) {
        update_server();
    }
}
