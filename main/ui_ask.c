#include "esp_attr.h"
#include "ui_ask.h"

#include <string.h>

#include "alert.h"
#include "bsp/esp-bsp.h"
#include "esp_log.h"
#include "file_server.h"
#include "wifi_mgr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "lvgl.h"
#include "lvgl_private.h"  // lv_text_get_next_line: the label's own line breaking
#include "ui.h"
#include "glass_theme.h"
#include "ui_common.h"

static const char *TAG = "ask";

static lv_font_t *s_f16, *s_f20, *s_f22, *s_f26, *s_f34;
static SemaphoreHandle_t s_busy, s_done;
static volatile bool s_active;
static volatile int s_choice;          // button index, -2 = cancelled
static EXT_RAM_BSS_ATTR char s_text[512];
static lv_obj_t *s_ov, *s_ta;
static EXT_RAM_BSS_ATTR char s_fit[UI_ASK_MSG_MAX + 1];  // the fitted message (the label copies it at once)

static bool utf8_cont(char c) { return ((unsigned char)c & 0xC0) == 0x80; }

// UI_ASK_MSG_MAX: a longer message keeps its head and its tail, cut at character boundaries
static const char *fit_message(const char *m)
{
    size_t n = strlen(m);
    if (n <= UI_ASK_MSG_MAX) return m;
    size_t h = UI_ASK_MSG_PART, t = n - UI_ASK_MSG_PART;
    while (h > 0 && utf8_cont(m[h])) h--;  // the head ends before a character starts
    while (t < n && utf8_cont(m[t])) t++;  // the tail starts at one
    memcpy(s_fit, m, h);
    memcpy(s_fit + h, "\n...\n", 5);
    memcpy(s_fit + h + 5, m + t, n - t);
    s_fit[h + 5 + n - t] = 0;
    return s_fit;
}

// The message as labels of MSG_CHUNK_LINES lines each, broken exactly where one label would break them.
// LVGL lays a label's whole text out again for every band of the screen it redraws (tiny TTF: every letter's
// width read again), so a single 2 KB label made scrolling crawl (2026-12-10); a part off the screen is
// not drawn at all. Returned: the column holding them (ui_ask_text makes it a small scrolling box).
#define MSG_CHUNK_LINES 6
static EXT_RAM_BSS_ATTR char s_chunk[UI_ASK_MSG_MAX + 1];

static lv_obj_t *message_box(lv_obj_t *parent, const char *text)
{
    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_CLICKABLE);  // a drag on the text scrolls the card, like on a label
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_update_layout(parent);
    lv_text_attributes_t at = {0};
    at.max_width = lv_obj_get_content_width(parent);  // 370 px: the same in ui_ask_text (other pads, same width)
    at.text_flags = LV_TEXT_FLAG_NONE;
    size_t start = 0, n = strlen(text);
    do {
        size_t end = start;
        for (int i = 0; i < MSG_CHUNK_LINES && end < n; i++) {
            uint32_t step = lv_text_get_next_line(text + end, LV_TEXT_LEN_MAX, s_f26, NULL, &at);
            if (!step) break;
            end += step;
        }
        if (end == start) end = n;  // nothing measurable left: the rest in one piece
        size_t len = end - start;
        if (len && text[end - 1] == '\n' && end < n) len--;  // the next label starts a new line anyway
        memcpy(s_chunk, text + start, len);
        s_chunk[len] = 0;
        lv_obj_t *l = lv_label_create(box);
        lv_obj_set_width(l, LV_PCT(100));
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_font(l, s_f26, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(GL_TEXT), 0);
        lv_label_set_text(l, s_chunk);
        if (start == 0) lv_obj_set_style_pad_row(box, lv_obj_get_style_text_line_space(l, 0), 0);
        start = end;
    } while (start < n);
    return box;
}


static bool init_once(void)
{
    if (!s_busy) {
        s_busy = xSemaphoreCreateMutex();
        s_done = xSemaphoreCreateBinary();
    }
    if (!s_f26) {  // display lock held by the caller
        s_f16 = (lv_font_t *)glass_font(16);  // mode keys "ABC", "abc"
        s_f20 = (lv_font_t *)glass_font(20);  // mode key "1#"
        s_f22 = (lv_font_t *)glass_font(22);  // the watch's typeface (Turkish letters included)
        s_f26 = (lv_font_t *)glass_font(26);
        s_f34 = (lv_font_t *)glass_font(34);  // header
        if (!s_f22 || !s_f26) ESP_LOGE(TAG, "TTF font failed");
    }
    return s_f22 && s_f26;
}

static void anim_opa(void *obj, int32_t v) { lv_obj_set_style_opa((lv_obj_t *)obj, (lv_opa_t)v, 0); }

// title NULL: the sender logo row; otherwise the watch's own
// heading in `title_color` (e.g. a battery warning)
static lv_obj_t *overlay_titled(bool codex, const char *title, uint32_t title_color, const char *message)
{
    lv_obj_t *o = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(o, lv_color_hex(GL_BG), 0);  // the glass theme
    lv_obj_set_style_bg_grad_color(o, lv_color_hex(GL_BG_LOW), 0);
    lv_obj_set_style_bg_grad_dir(o, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(o, 20, 0);
    lv_obj_set_style_pad_top(o, 26, 0);
    lv_obj_set_style_pad_bottom(o, 12, 0);
    lv_obj_set_style_pad_row(o, 12, 0);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_COLUMN);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);  // nothing below reacts
    // header: centred logos; only the sender blinks
    lv_obj_t *h = lv_obj_create(o);
    lv_obj_remove_style_all(h);
    lv_obj_set_size(h, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(h, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(h, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(h, 20, 0);
    lv_obj_remove_flag(h, LV_OBJ_FLAG_CLICKABLE);
    if (title) {
        lv_obj_t *tl = lv_label_create(h);
        lv_obj_set_style_text_font(tl, s_f34 ? s_f34 : glass_font(26), 0);
        lv_obj_set_style_text_color(tl, lv_color_hex(title_color), 0);
        lv_label_set_text(tl, title);
    } else {
        extern const lv_image_dsc_t claude_logo, openai_logo;
        lv_obj_t *claude = lv_image_create(h);
        lv_image_set_src(claude, &claude_logo);
        lv_obj_set_style_image_recolor(claude, lv_color_hex(0xd97757), 0);
        lv_obj_set_style_image_recolor_opa(claude, LV_OPA_COVER, 0);
        // sender logos, Claude and OpenAI, the sender's one blinking (added by Codex)
        lv_obj_t *openai = lv_image_create(h);
        lv_image_set_src(openai, &openai_logo);
        lv_obj_set_style_image_recolor(openai, lv_color_white(), 0);
        lv_obj_set_style_image_recolor_opa(openai, LV_OPA_COVER, 0);
        lv_anim_t an;  // blinks while the question waits (deleted with the overlay)
        lv_anim_init(&an);
        lv_anim_set_var(&an, codex ? openai : claude);
        lv_anim_set_exec_cb(&an, anim_opa);
        lv_anim_set_values(&an, LV_OPA_COVER, 40);
        lv_anim_set_duration(&an, 500);
        lv_anim_set_reverse_duration(&an, 500);
        lv_anim_set_repeat_count(&an, LV_ANIM_REPEAT_INFINITE);
        lv_anim_start(&an);
    }
    message_box(o, fit_message(message));
    return o;
}

static lv_obj_t *overlay(bool codex, const char *message) { return overlay_titled(codex, NULL, 0, message); }

static void buzz(void);

/* ---------- notification (notify tool): shown, not waited for ---------- */

static lv_obj_t *s_nov;       // the notification card (top layer)
static lv_timer_t *s_ntimer;  // closes it after its seconds

static void notify_close(void)  // display lock held
{
    if (s_ntimer) {
        lv_timer_delete(s_ntimer);
        s_ntimer = NULL;
    }
    if (s_nov) {
        lv_obj_delete(s_nov);
        s_nov = NULL;
    }
}
static void on_notify_ok(lv_event_t *e) { (void)e; notify_close(); }
static void on_notify_timer(lv_timer_t *t)
{
    (void)t;
    s_ntimer = NULL;  // a one-shot timer deletes itself after this call
    notify_close();
}

static bool notify_show(bool codex, const char *title, uint32_t color, const char *message, int seconds, bool quiet)
{
    bsp_display_lock(0);
    bool ok = init_once();
    if (ok) {
        notify_close();  // a newer notification replaces the older one
        ui_screen_on();
        lv_obj_t *o = overlay_titled(codex, title, color, message);
        lv_obj_t *b = lv_button_create(o);
        lv_obj_set_size(b, LV_PCT(100), 64);
        lv_obj_set_style_radius(b, 32, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(C_ACCENT), 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_border_color(b, lv_color_hex(GL_MARK), 0);
        lv_obj_t *l = lv_label_create(b);
        lv_obj_set_style_text_font(l, s_f26, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(0xe0f4ff), 0);
        lv_label_set_text(l, "OK");
        lv_obj_center(l);
        lv_obj_add_event_cb(b, on_notify_ok, LV_EVENT_CLICKED, NULL);
        s_nov = o;
        s_ntimer = lv_timer_create(on_notify_timer, (uint32_t)seconds * 1000u, NULL);
        lv_timer_set_repeat_count(s_ntimer, 1);
        lv_display_trigger_activity(NULL);
    }
    bsp_display_unlock();
    if (ok && !quiet) buzz();  // chime + double vibration, as for a question
    return ok;
}

bool ui_ask_notify(bool codex, const char *message, int seconds, bool quiet) { return notify_show(codex, NULL, 0, message, seconds, quiet); }

bool ui_ask_alert(const char *title, uint32_t color, const char *message, int seconds)
{
    return notify_show(false, title, color, message, seconds, false);
}

static void on_button(lv_event_t *e)
{
    s_choice = (int)(intptr_t)lv_event_get_user_data(e);
    xSemaphoreGive(s_done);
}

static void on_kb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_READY) {
        strncpy(s_text, lv_textarea_get_text(s_ta), sizeof(s_text) - 1);
        s_text[sizeof(s_text) - 1] = 0;
        s_choice = 0;
        xSemaphoreGive(s_done);
    } else if (c == LV_EVENT_CANCEL) {
        s_choice = -2;
        xSemaphoreGive(s_done);
    }
}

// Turkish Q layout (lower / upper); the "1#" page is LVGL's default.
#define KB_FLAGS LV_KEYBOARD_CTRL_BUTTON_FLAGS
#define K(w) (w)
// The keyboard spans almost the whole width (the upper rows are far from the round
// corners); only the bottom row is kept inside, by an invisible key at each end.
#define SP " "
#define GAP (LV_BUTTONMATRIX_CTRL_HIDDEN | 1)
static const char *const kb_lower[] = {
    "1#", "q", "w", "e", "r", "t", "y", "u", "ı", "o", "p", LV_SYMBOL_BACKSPACE, "\n",
    "ABC", "a", "s", "d", "f", "g", "h", "j", "k", "l", "ş", "i", "\n",
    "ğ", "ü", "z", "x", "c", "v", "b", "n", "m", "ö", "ç", ".", "\n",
    SP, LV_SYMBOL_NEW_LINE, LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, LV_SYMBOL_OK, SP, ""};
static const char *const kb_upper[] = {
    "1#", "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", LV_SYMBOL_BACKSPACE, "\n",
    "abc", "A", "S", "D", "F", "G", "H", "J", "K", "L", "Ş", "İ", "\n",
    "Ğ", "Ü", "Z", "X", "C", "V", "B", "N", "M", "Ö", "Ç", ",", "\n",
    SP, LV_SYMBOL_NEW_LINE, LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, LV_SYMBOL_OK, SP, ""};
static const lv_buttonmatrix_ctrl_t kb_ctrl[] = {
    KB_FLAGS | 6, K(4), K(4), K(4), K(4), K(4), K(4), K(4), K(4), K(4), K(4), LV_BUTTONMATRIX_CTRL_CHECKED | 5,
    KB_FLAGS | 7, K(4), K(4), K(4), K(4), K(4), K(4), K(4), K(4), K(4), K(4), K(4),
    K(1), K(1), K(1), K(1), K(1), K(1), K(1), K(1), K(1), K(1), K(1), K(1),
    GAP, KB_FLAGS | 4, LV_BUTTONMATRIX_CTRL_CHECKED | 4, 12, LV_BUTTONMATRIX_CTRL_CHECKED | 4, KB_FLAGS | 4, GAP};

// the "1#" page: LVGL's symbol layout, with the same inset bottom row.
// No "hide keyboard" key on any page: in LVGL it sends CANCEL, which closed the
// question; a new-line key (↵) takes its place, so a question ends only by an answer or the timeout.
static const char *const kb_spec[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", LV_SYMBOL_BACKSPACE, "\n",
    "abc", "+", "&", "/", "*", "=", "%", "!", "?", "#", "<", ">", "\n",
    "\\", "@", "$", "(", ")", "{", "}", "[", "]", ";", "\"", "'", "\n",
    SP, LV_SYMBOL_NEW_LINE, LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, LV_SYMBOL_OK, SP, ""};
static const lv_buttonmatrix_ctrl_t kb_spec_ctrl[] = {
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, LV_BUTTONMATRIX_CTRL_CHECKED | 2,
    KB_FLAGS | 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    GAP, KB_FLAGS | 4, LV_BUTTONMATRIX_CTRL_CHECKED | 4, 12, LV_BUTTONMATRIX_CTRL_CHECKED | 4, KB_FLAGS | 4, GAP};

// The mode keys' captions ("1#", "ABC", "abc") do not fit the 22 px font: draw them smaller.
static void on_key_draw(lv_event_t *e)
{
    lv_draw_task_t *t = lv_event_get_draw_task(e);
    lv_draw_label_dsc_t *d = lv_draw_task_get_label_dsc(t);
    if (!d || d->base.part != LV_PART_ITEMS || !s_f16 || !s_f20) return;
    const char *txt = lv_buttonmatrix_get_button_text(lv_event_get_current_target(e), d->base.id1);
    if (!txt) return;
    const lv_font_t *f = !strcmp(txt, "1#") ? s_f20 : (!strcmp(txt, "ABC") || !strcmp(txt, "abc")) ? s_f16 : NULL;
    if (!f) return;
    // the caption's box was sized and centred for the keyboard's font: centre the
    // smaller text inside it (horizontally by alignment, vertically by an offset)
    d->ofs_y += (lv_font_get_line_height(d->font) - lv_font_get_line_height(f)) / 2;
    d->align = LV_TEXT_ALIGN_CENTER;
    d->font = f;
}

#define KB_EDGE 6   // keyboard distance from the screen edge
#define TEXT_IN 14  // question and text box: KB_EDGE + 14 = the usual 20 px

static void buzz(void)
{
    alert_message_async();  // Settings > System Sounds > MCP sounds: chime with the vibration
    alert_buzz(120);
    vTaskDelay(pdMS_TO_TICKS(100));
    alert_buzz(120);
}

static ui_ask_result_t wait_answer(int timeout_s)
{
    s_active = true;
    // no modem power save while a question is open: the answer must get through
    // (measured: beacon timeouts every ~9 s in power save while waiting)
    wifi_mgr_set_performance(true);
    buzz();
    bool got = xSemaphoreTake(s_done, pdMS_TO_TICKS(timeout_s * 1000)) == pdTRUE;
    bsp_display_lock(0);
    if (s_ov) {
        lv_obj_delete(s_ov);
        s_ov = NULL;
        s_ta = NULL;
    }
    lv_display_trigger_activity(NULL);
    bsp_display_unlock();
    s_active = false;
    // full power stays on: the answer still has to go out (the caller switches it back)
    if (!got) return UI_ASK_TIMEOUT;
    return s_choice == -2 ? UI_ASK_CANCELLED : UI_ASK_OK;
}

static ui_ask_result_t begin(void)
{
    if (!s_busy || !s_f26) {
        bsp_display_lock(0);
        bool ok = init_once();
        bsp_display_unlock();
        if (!ok) return UI_ASK_ERROR;
    }
    if (xSemaphoreTake(s_busy, 0) != pdTRUE) return UI_ASK_BUSY;  // another question is open
    xSemaphoreTake(s_done, 0);  // drop a stale answer
    s_choice = -1;
    return UI_ASK_OK;
}

ui_ask_result_t ui_ask_choice(bool codex, const char *message, const char *const *buttons, int n, int timeout_s, int *index)
{
    if (n < 1 || n > UI_ASK_MAX_BUTTONS) return UI_ASK_ERROR;
    ui_ask_result_t b0 = begin();
    if (b0 != UI_ASK_OK) return b0;
    bsp_display_lock(0);
    ui_screen_on();
    s_ov = overlay(codex, message);
    lv_obj_t *box = lv_obj_create(s_ov);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(box, n <= 2 ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_gap(box, 12, 0);
    lv_obj_set_style_pad_top(box, 10, 0);
    for (int i = 0; i < n; i++) {
        lv_obj_t *b = lv_button_create(box);
        lv_obj_set_height(b, n <= 2 ? 72 : 60);
        if (n <= 2) lv_obj_set_flex_grow(b, 1);
        else lv_obj_set_width(b, LV_PCT(100));
        lv_obj_set_style_radius(b, 30, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(i == 0 ? C_ACCENT : 0x0f1a24), 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_border_color(b, lv_color_hex(GL_MARK), 0);
        lv_obj_set_style_text_color(b, lv_color_hex(i == 0 ? 0xe0f4ff : GL_TEXT), 0);
        lv_obj_t *l = lv_label_create(b);
        lv_obj_set_style_text_font(l, s_f26, 0);
        lv_label_set_text(l, buttons[i]);
        lv_obj_center(l);
        lv_obj_add_event_cb(b, on_button, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    lv_display_trigger_activity(NULL);
    bsp_display_unlock();
    ui_ask_result_t r = wait_answer(timeout_s);
    if (r == UI_ASK_OK) *index = s_choice;
    xSemaphoreGive(s_busy);
    return r;
}

ui_ask_result_t ui_ask_text(bool codex, const char *message, const char *placeholder, int timeout_s, char *out, size_t out_len)
{
    ui_ask_result_t b0 = begin();
    if (b0 != UI_ASK_OK) return b0;
    s_text[0] = 0;
    bsp_display_lock(0);
    ui_screen_on();
    s_ov = overlay(codex, message);
    lv_obj_set_style_pad_row(s_ov, 8, 0);
    // wide keyboard: the screen keeps a 6 px edge, the text above stays 20 px in
    lv_obj_set_style_pad_hor(s_ov, KB_EDGE, 0);
    lv_obj_t *msg = lv_obj_get_child(s_ov, 1);
    lv_obj_set_width(msg, LV_PCT(100));
    lv_obj_set_style_pad_hor(msg, TEXT_IN, 0);
    lv_obj_set_style_max_height(msg, 120, 0);
    lv_obj_add_flag(msg, LV_OBJ_FLAG_SCROLLABLE);
    s_ta = lv_textarea_create(s_ov);
    lv_obj_set_size(s_ta, 410 - 2 * (KB_EDGE + TEXT_IN), 96);
    lv_obj_set_style_margin_left(s_ta, TEXT_IN, 0);
    lv_obj_set_style_text_font(s_ta, s_f26, 0);
    // characters, not bytes: the keyboard types at most 2 bytes per letter (Turkish), so this fits s_text whole
    // (511 characters could be 1022 bytes, and the copy below cut a letter in two: an answer that is not UTF-8)
    lv_textarea_set_max_length(s_ta, (sizeof(s_text) - 1) / 2);
    if (placeholder && placeholder[0]) lv_textarea_set_placeholder_text(s_ta, placeholder);
    lv_obj_t *kb = lv_keyboard_create(s_ov);
    lv_obj_set_size(kb, LV_PCT(100), 230);
    lv_obj_set_flex_grow(kb, 1);
    lv_obj_set_style_text_font(kb, s_f22, 0);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_TEXT_LOWER, kb_lower, kb_ctrl);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_TEXT_UPPER, kb_upper, kb_ctrl);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_SPECIAL, kb_spec, kb_spec_ctrl);
    lv_obj_set_style_pad_left(kb, 0, 0);   // the theme's 30 px side inset is not needed here
    lv_obj_set_style_pad_right(kb, 0, 0);
    lv_keyboard_set_textarea(kb, s_ta);
    lv_obj_add_flag(kb, LV_OBJ_FLAG_SEND_DRAW_TASK_EVENTS);
    lv_obj_add_event_cb(kb, on_key_draw, LV_EVENT_DRAW_TASK_ADDED, NULL);
    lv_obj_add_event_cb(kb, on_kb, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(kb, on_kb, LV_EVENT_CANCEL, NULL);
    lv_display_trigger_activity(NULL);
    bsp_display_unlock();
    ui_ask_result_t r = wait_answer(timeout_s);
    if (r == UI_ASK_OK) {
        strncpy(out, s_text, out_len - 1);
        out[out_len - 1] = 0;
    }
    xSemaphoreGive(s_busy);
    return r;
}

bool ui_ask_active(void) { return s_active; }
bool ui_ask_notice_open(void) { return s_nov != NULL; }

void ui_ask_dismiss(void)
{
    if (!s_active) return;
    s_choice = -2;  // reported as UI_ASK_CANCELLED
    xSemaphoreGive(s_done);
}
