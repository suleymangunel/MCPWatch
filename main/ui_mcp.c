// "MCP" app: menu for the watch's MCP server (spirit level tools).
#include "esp_attr.h"
#include "ui_mcp.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "ble.h"
#include "buddy.h"
#include "cli_status.h"
#include "esp_log.h"

#include "mcp_server.h"
#include "queue_client.h"
#include "settings.h"
#include "glass_theme.h"
#include "ui_common.h"
#include "wifi_mgr.h"

static lv_obj_t *s_menu, *s_menu_info;
static lv_obj_t *s_srv, *s_srv_sw, *s_srv_state;
static lv_obj_t *s_conn, *s_conn_lbl, *s_conn_tok, *s_conn_cmd, *s_direct_sw;
static lv_obj_t *s_tools;
static lv_obj_t *s_log, *s_log_lbl;
static lv_obj_t *s_tok, *s_tok_btn, *s_tok_lbl, *s_tok_big;
// Buddy app (desktop icon): a menu with the two pages that show what Claude is doing
static lv_obj_t *s_buddy;
static lv_obj_t *s_bd, *s_bd_lbl;  // Claude Desktop (Bluetooth, Hardware Buddy)
static lv_obj_t *s_cc, *s_cc_lbl;  // Claude Code (terminal, via its hooks)
static bool s_tok_armed;
static lv_obj_t *s_q, *s_q_sw, *s_q_lbl, *s_q_dd, *s_q_slp, *s_q_slp_note, *s_q_set, *s_q_timer, *s_q_cancel;
// Set timer applies the pending interval and arms timed wake-ups.
static int s_pend_min = -1;
static bool s_pend_sleep;
static const int Q_MIN[] = {1, 3, 5, 10, 15, 30, 60};
#define N_QMIN (int)(sizeof(Q_MIN) / sizeof(Q_MIN[0]))

static void back_menu(lv_event_t *e) { (void)e; go(s_menu, false); }
static void back_desk(lv_event_t *e) { (void)e; ui_go_desktop(); }

static const char *state_text(void)
{
    wifi_mgr_status_t w;
    wifi_mgr_get_status(&w);
    if (!mcp_enabled()) return LV_SYMBOL_CLOSE "  Off";
    if (mcp_running()) return LV_SYMBOL_OK "  Running";
    if (!settings_get_wifi()) return LV_SYMBOL_WARNING "  Wi-Fi is off (Settings)";
    return LV_SYMBOL_WIFI "  Waiting for Wi-Fi";
}

static void sync_sleep(void);

// Claude Desktop page: the Hardware Buddy link and what the desktop session reports
static void bd_refresh(void)
{
    if (!s_bd_lbl) return;
    static EXT_RAM_BSS_ATTR buddy_view_t v;  // static: ~1.9 KB with the text, only the LVGL task runs this
    buddy_view(&v);
    static EXT_RAM_BSS_ATTR char buf[1200];
    int n;
    if (!ble_is_enabled()) n = snprintf(buf, sizeof(buf), "Bluetooth is off (Settings > Bluetooth).");
    else if (!ble_connected()) n = snprintf(buf, sizeof(buf), "Waiting for Claude Desktop\nas %s", ble_name());
    else if (!ble_encrypted()) n = snprintf(buf, sizeof(buf), "Pairing...");
    else if (!v.linked) n = snprintf(buf, sizeof(buf), "Connected, no news from the desktop yet.");
    else {
        n = snprintf(buf, sizeof(buf), "Sessions: %d  (%d working, %d waiting)\nNow: %s\nTokens today: %.0f", v.total,
                     v.running, v.waiting, v.msg[0] ? v.msg : "-", v.tokens_today);
        if (v.n_entries) n += snprintf(buf + n, sizeof(buf) - n, "\n\nRecent:");
        for (int i = 0; i < v.n_entries && n < (int)sizeof(buf); i++)
            n += snprintf(buf + n, sizeof(buf) - n, "\n- %s", v.entries[i]);
    }
    if (n < (int)sizeof(buf))
        snprintf(buf + n, sizeof(buf) - n, "\n\nOn the watch: %lu allowed, %lu denied\nAnswer time (median): %lu s",
                 (unsigned long)v.approved, (unsigned long)v.denied, (unsigned long)v.velocity_s);
    lv_label_set_text(s_bd_lbl, buf);
}

// Claude Code page: what the terminal Claude Code reports through its hooks
static void cc_refresh(void)
{
    if (!s_cc_lbl) return;
    static EXT_RAM_BSS_ATTR cli_view_t v;  // static: only the LVGL task runs this
    cli_view(&v);
    static EXT_RAM_BSS_ATTR char buf[900];
    int n;
    if (!v.seen) {
        n = snprintf(buf, sizeof(buf), "No news from Claude Code yet.");
    } else {
        n = snprintf(buf, sizeof(buf), "%s\nNow: %s\nLast event: %lu s ago",
                     v.waiting ? "Waiting for you" : v.working ? "Working" : "Idle", v.now[0] ? v.now : "-",
                     (unsigned long)v.age_s);
        if (v.n_entries) n += snprintf(buf + n, sizeof(buf) - n, "\n\nRecent:");
        for (int i = 0; i < v.n_entries && n < (int)sizeof(buf); i++)
            n += snprintf(buf + n, sizeof(buf) - n, "\n- %s", v.entries[i]);
    }
    lv_label_set_text(s_cc_lbl, buf);
}

// a long token in groups of four, three groups per line (typed as one word); a short one in two halves
static void token_grouped(char *out, size_t len, const char *tok)
{
    int tl = (int)strlen(tok);
    if (tl <= 12) {
        snprintf(out, len, "%.6s\n%s", tok, tl > 6 ? tok + 6 : "");
        return;
    }
    int o = 0;
    for (int i = 0; i < tl && o < (int)len - 2; i++) {
        if (i && i % 4 == 0) out[o++] = i % 12 == 0 ? '\n' : ' ';
        out[o++] = tok[i];
    }
    out[o] = 0;
}

static void refresh(void)
{
    wifi_mgr_status_t w;
    wifi_mgr_get_status(&w);
    lv_label_set_text_fmt(s_menu_info, "%s\n%u calls since start", state_text(), (unsigned)mcp_call_count());
    lv_label_set_text(s_srv_state, state_text());
    if (mcp_enabled()) lv_obj_add_state(s_srv_sw, LV_STATE_CHECKED);
    else lv_obj_remove_state(s_srv_sw, LV_STATE_CHECKED);
    lv_label_set_text_fmt(s_conn_lbl, "URL\nhttp://%s/mcp", w.ip[0] ? w.ip : "-");
    // token big for reading, typed as one word: an old short one in two halves of 6, a long one
    // (26 characters) in groups of 4, three groups per line, a little smaller
    const char *tok = mcp_token();
    int tl = (int)strlen(tok);
    char g[48];
    token_grouped(g, sizeof(g), tok);
    lv_obj_set_style_text_font(s_conn_tok, glass_font(tl <= 12 ? 48 : 36), 0);
    lv_label_set_text(s_conn_tok, g);
    if (mcp_direct_http()) lv_obj_add_state(s_direct_sw, LV_STATE_CHECKED);
    else lv_obj_remove_state(s_direct_sw, LV_STATE_CHECKED);
    if (mcp_direct_http())
        lv_label_set_text_fmt(s_conn_cmd,
                              "%sOn the computer: mac/install.sh or windows\\install.cmd (or watch_queue.py pair), then Allow here.\n\n"
                              "Direct HTTP, without the bridge - type the token above as ONE word (%d characters):\n"
                              "claude mcp add --scope user --transport http watch http://%s/mcp --header "
                              "\"Authorization: Bearer <token>\"\n\nThis sends the token over the network with every "
                              "request: anyone listening on the network can take it. Prefer the bridge.",
                              mcp_token_is_short() ? "SHORT TOKEN (48 bits): MCP > New token makes a stronger one.\n\n"
                                                   : "",
                              tl, w.ip[0] ? w.ip : "<ip>");
    else
        lv_label_set_text_fmt(s_conn_cmd,
                              "%sOn the computer: mac/install.sh or windows\\install.cmd (or watch_queue.py pair), then Allow "
                              "here - it writes ~/.mcpwatch_token. The computer then signs every request: the token never crosses the "
                              "network again.\n\nDirect HTTP is off: a client that sends the token itself "
                              "(claude mcp add --header \"Authorization: Bearer ...\") is refused. Switch it on only "
                              "for a computer without the bridge.",
                              mcp_token_is_short() ? "SHORT TOKEN (48 bits): MCP > New token makes a stronger one.\n\n"
                                                   : "");
    if (queue_enabled()) lv_obj_add_state(s_q_sw, LV_STATE_CHECKED);
    else lv_obj_remove_state(s_q_sw, LV_STATE_CHECKED);
    lv_label_set_text_fmt(s_q_lbl, "Queue: %s:8765\nLast check: %s", queue_host()[0] ? queue_host() : "auto", queue_status());
    if (s_q_slp) sync_sleep();
    mcp_call_t c[12];
    int n = mcp_recent(c, 12);
    char buf[640] = "";
    size_t o = 0;
    for (int i = 0; i < n && o < sizeof(buf) - 48; i++) {
        struct tm tm;
        localtime_r(&c[i].when, &tm);
        o += snprintf(buf + o, sizeof(buf) - o, "%02d:%02d:%02d  %s%s\n", tm.tm_hour, tm.tm_min, tm.tm_sec, c[i].tool,
                      c[i].ok ? "" : "  (refused)");
    }
    lv_label_set_text(s_log_lbl, n ? buf : "No calls yet");
}

static void on_direct_sw(lv_event_t *e)
{
    mcp_set_direct_http(lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED));
    refresh();
}

static void on_srv_sw(lv_event_t *e)
{
    mcp_set_enabled(lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED));
}
static void load_pending(void)
{
    s_pend_min = queue_interval();
    s_pend_sleep = queue_sleep_enabled();
}

static bool pending_changed(void)
{
    return s_pend_min != queue_interval() || s_pend_sleep != queue_sleep_enabled();
}

// "Sleep between checks": settable only with 15 min or more, otherwise shown Off and locked
static void sync_sleep(void)
{
    if (s_pend_min < 0) load_pending();
    bool allowed = s_pend_min >= queue_sleep_min();
    if (!allowed) s_pend_sleep = false;
    if (allowed) lv_obj_remove_state(s_q_slp, LV_STATE_DISABLED);
    else lv_obj_add_state(s_q_slp, LV_STATE_DISABLED);
    if (s_pend_sleep) lv_obj_add_state(s_q_slp, LV_STATE_CHECKED);
    else lv_obj_remove_state(s_q_slp, LV_STATE_CHECKED);
    lv_obj_set_style_opa(lv_obj_get_parent(s_q_slp), allowed ? LV_OPA_COVER : LV_OPA_50, 0);
    lv_label_set_text(s_q_slp_note, allowed ? "Deep sleep between checks: the watch wakes silently, looks for "
                                              "messages and sleeps again. Only a question turns the screen on. "
                                              "Works also when \"Check on every wake-up\" is off."
                                            : "Needs a check interval of 15 min or more\n(Settings > Developer mode allows less).");
    // the button lights up while there are choices not set yet; below 15 min it is off
    bool dirty = pending_changed();
    lv_obj_set_style_bg_color(s_q_set, lv_color_hex(dirty ? C_ACCENT : C_CARD), 0);
    if (allowed) lv_obj_remove_state(s_q_set, LV_STATE_DISABLED);
    else lv_obj_add_state(s_q_set, LV_STATE_DISABLED);
    lv_obj_set_style_opa(s_q_set, allowed ? LV_OPA_COVER : LV_OPA_40, 0);
    int64_t in = queue_next_check_in(time(NULL));
    // "Cancel timer" only while a timer is active
    if (in >= 0) lv_obj_remove_flag(s_q_cancel, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_q_cancel, LV_OBJ_FLAG_HIDDEN);
    if (dirty) {
        lv_label_set_text(s_q_timer, "Not set yet: press Set timer.");
    } else if (in >= 0) {
        time_t at = time(NULL) + in;
        struct tm tm;
        localtime_r(&at, &tm);
        lv_label_set_text_fmt(s_q_timer, "Timer active: every %d min, next check %02d:%02d.", queue_interval(),
                              tm.tm_hour, tm.tm_min);
    } else {
        if (queue_enabled())
            lv_label_set_text_fmt(s_q_timer, "Timer off: checks when you wake the watch, every %d min while awake.",
                                  queue_interval());
        else
            lv_label_set_text(s_q_timer, "Timer off: no automatic checks (\"Check on every wake-up\" is off).");
    }
}

static void on_q_dd(lv_event_t *e)
{
    (void)e;
    if (s_pend_min < 0) load_pending();
    s_pend_min = Q_MIN[lv_dropdown_get_selected(s_q_dd)];
    if (s_pend_min < queue_sleep_min()) {  // no timer below 15 min (Developer mode: 1): applies at once
        queue_set_interval(s_pend_min);
        queue_set_sleep(false);
        load_pending();
    }
    sync_sleep();
}

static void on_q_slp(lv_event_t *e)
{
    if (s_pend_min < 0) load_pending();
    s_pend_sleep = lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED);
    if (!s_pend_sleep && queue_sleep_enabled()) queue_set_sleep(false);
    sync_sleep();
}

// Set timer enables sleep between checks and starts the countdown now.
static void on_q_set(lv_event_t *e)
{
    (void)e;
    if (s_pend_min < 0) load_pending();
    queue_set_interval(s_pend_min);
    queue_set_sleep(true);  // Set timer always arms timed wakes for an eligible interval.
    queue_timer_restart();
    load_pending();
    sync_sleep();
    int64_t in = queue_next_check_in(time(NULL));
    ESP_LOGI("mcp_ui", "Set timer: every %d min, sleep between checks %s, check on wake-up %s -> %s",
             queue_interval(), queue_sleep_enabled() ? "ON" : "off", queue_enabled() ? "on" : "off",
             in >= 0 ? "timed checks ACTIVE" : "no timed checks (awake only)");
    if (in >= 0) ESP_LOGI("mcp_ui", "next timed check in %lld s (asleep: timed wake-up, awake: checked then)", (long long)in);
    char msg[96];
    if (in >= 0) {
        time_t at = time(NULL) + in;
        struct tm tm;
        localtime_r(&at, &tm);
        snprintf(msg, sizeof(msg), LV_SYMBOL_OK "  Timer set\nevery %d min, next check %02d:%02d", queue_interval(),
                 tm.tm_hour, tm.tm_min);
    } else {
        if (queue_enabled())
            snprintf(msg, sizeof(msg), LV_SYMBOL_OK "  Saved\nno timer: checks when you wake the watch");
        else
            snprintf(msg, sizeof(msg), LV_SYMBOL_OK "  Saved\nno timer, no automatic checks");
    }
    ui_toast(msg);
}

// "Cancel timer": timed checks off, the interval stays as it is
static void on_q_cancel(lv_event_t *e)
{
    (void)e;
    queue_set_sleep(false);
    load_pending();
    sync_sleep();
    ESP_LOGI("mcp_ui", "Cancel timer: timed checks off (every %d min while awake)", queue_interval());
    char msg[96];
    if (queue_enabled())
        snprintf(msg, sizeof(msg), LV_SYMBOL_CLOSE "  Timer cancelled\nchecks only when you wake the watch (every %d min while awake)",
                 queue_interval());
    else
        snprintf(msg, sizeof(msg), LV_SYMBOL_CLOSE "  Timer cancelled\nno automatic checks");
    ui_toast(msg);
}

static void on_q_now(lv_event_t *e)
{
    (void)e;
    queue_check_now();
}

static void on_q_sw(lv_event_t *e)
{
    queue_set_enabled(lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED));
    if (s_q_slp) sync_sleep();  // the timer status text depends on it
}
static void on_tool_sw(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    mcp_tool_set_enabled(i, lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED));
}
static void on_tok(lv_event_t *e)
{
    (void)e;
    if (!s_tok_armed) {
        s_tok_armed = true;
        lv_label_set_text(lv_obj_get_child(s_tok_btn, 0), "Tap again to confirm");
        lv_obj_set_style_bg_color(s_tok_btn, lv_color_hex(C_BAD), 0);
        return;
    }
    s_tok_armed = false;
    mcp_new_token();
    lv_label_set_text(lv_obj_get_child(s_tok_btn, 0), "New token");
    lv_obj_set_style_bg_color(s_tok_btn, lv_color_hex(C_ACCENT), 0);
    // the new token big and grouped, like MCP > Connection (2026-12-05: the small text could not be read)
    char g[48];
    token_grouped(g, sizeof(g), mcp_token());
    lv_label_set_text(s_tok_big, g);
    lv_obj_remove_flag(s_tok_big, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(s_tok_lbl, "The old token no longer works. The computer pairs again by itself at its next request (or run\n"
                                 "watch_queue.py pair): press Allow here. The bridge reads the new token by itself.");
}

static void open_page(lv_obj_t *scr)
{
    s_tok_armed = false;
    refresh();
    go(scr, true);
}
static void on_m_srv(lv_event_t *e) { (void)e; open_page(s_srv); }
static void on_m_conn(lv_event_t *e) { (void)e; open_page(s_conn); }
static void on_m_tools(lv_event_t *e) { (void)e; open_page(s_tools); }
static void on_m_log(lv_event_t *e) { (void)e; open_page(s_log); }
// Buddy: menu -> Claude Desktop / Claude Code; back and a right swipe go one level up
static void on_buddy_bd(lv_event_t *e)
{
    (void)e;
    bd_refresh();
    open_page(s_bd);
}
static void on_buddy_cc(lv_event_t *e)
{
    (void)e;
    cc_refresh();
    open_page(s_cc);
}
static void to_buddy(lv_event_t *e) { (void)e; go(s_buddy, false); }
static void to_desktop(lv_event_t *e) { (void)e; ui_go_desktop(); }
static void swipe_up_level(lv_event_t *e)
{
    lv_indev_t *in = lv_indev_active();
    if (!in || lv_indev_get_gesture_dir(in) != LV_DIR_RIGHT) return;
    lv_indev_wait_release(in);
    if (lv_event_get_current_target_obj(e) == s_buddy) ui_go_desktop();
    else go(s_buddy, false);
}
void ui_mcp_open_buddy(void) { go(s_buddy, true); }
static void on_m_q(lv_event_t *e)
{
    (void)e;
    load_pending();  // the page shows what is set; unset choices are dropped on leaving
    for (int i = 0; i < N_QMIN; i++) if (Q_MIN[i] == s_pend_min) lv_dropdown_set_selected(s_q_dd, i);
    sync_sleep();
    open_page(s_q);
}
static void on_m_tok(lv_event_t *e)
{
    (void)e;
    lv_label_set_text(s_tok_lbl, "Clients using the old token stop working.");
    lv_obj_add_flag(s_tok_big, LV_OBJ_FLAG_HIDDEN);
    open_page(s_tok);
}

static lv_obj_t *menu_button(lv_obj_t *col, const char *text, lv_event_cb_t cb)
{
    lv_obj_t *b = pill_button(col, text, LV_PCT(100), 58);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    return b;
}

static lv_obj_t *sub(const char *title, lv_obj_t **col)
{
    lv_obj_t *scr = new_screen();
    *col = page(scr, title, back_menu);
    swipe_back(scr, s_menu);
    return scr;
}

static lv_obj_t *white_label(lv_obj_t *parent)
{
    lv_obj_t *c = card(parent);
    lv_obj_t *l = small_label(c);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(l, lv_color_hex(GL_TEXT), 0);
    return l;
}

void ui_mcp_build(void)
{
    mcp_init();
    lv_obj_t *col;
    s_menu = new_screen();
    col = page(s_menu, "MCP", back_desk);
    swipe_back(s_menu, NULL);
    menu_button(col, LV_SYMBOL_POWER "  Server", on_m_srv);
    menu_button(col, LV_SYMBOL_WIFI "  Connection", on_m_conn);
    menu_button(col, LV_SYMBOL_LIST "  Tools", on_m_tools);
    menu_button(col, LV_SYMBOL_BARS "  Recent calls", on_m_log);
    menu_button(col, LV_SYMBOL_DOWNLOAD "  Check messages", on_m_q);
    menu_button(col, LV_SYMBOL_REFRESH "  New token", on_m_tok);
    s_menu_info = white_label(col);

    s_buddy = new_screen();
    col = page(s_buddy, "Buddy", to_desktop);
    lv_obj_add_event_cb(s_buddy, swipe_up_level, LV_EVENT_GESTURE, NULL);
    menu_button(col, LV_SYMBOL_KEYBOARD "  Claude Code", on_buddy_cc);
    menu_button(col, LV_SYMBOL_BLUETOOTH "  Claude Desktop", on_buddy_bd);
    lv_obj_t *bm = small_label(col);
    lv_obj_set_width(bm, LV_PCT(100));
    lv_label_set_long_mode(bm, LV_LABEL_LONG_WRAP);
    lv_label_set_text(bm, "What Claude is doing: Claude Code in the terminal (its hooks, over Wi-Fi) and Claude "
                          "Desktop (Hardware Buddy, over Bluetooth).");

    s_cc = new_screen();
    col = page(s_cc, "Claude Code", to_buddy);
    lv_obj_add_event_cb(s_cc, swipe_up_level, LV_EVENT_GESTURE, NULL);
    s_cc_lbl = white_label(col);
    lv_obj_t *ch = small_label(col);
    lv_obj_set_width(ch, LV_PCT(100));
    lv_label_set_long_mode(ch, LV_LABEL_LONG_WRAP);
    lv_label_set_text(ch, "Claude Code in the terminal, through its hooks (mac/watch_event.sh posts each event to "
                          "/hook/event). Set-up: README, Claude Code hooks.");

    s_bd = new_screen();
    col = page(s_bd, "Claude Desktop", to_buddy);
    lv_obj_add_event_cb(s_bd, swipe_up_level, LV_EVENT_GESTURE, NULL);
    s_bd_lbl = white_label(col);
    lv_obj_t *bh = small_label(col);
    lv_obj_set_width(bh, LV_PCT(100));
    lv_label_set_long_mode(bh, LV_LABEL_LONG_WRAP);
    lv_label_set_text(bh, "Permission prompts from Claude Desktop over Bluetooth (Hardware Buddy). Watch: Settings > "
                          "Bluetooth on. Claude Desktop: Developer > Open Hardware Buddy > Connect, then type the code "
                          "shown here. Prompts appear only when the session asks for permissions.");

    s_srv = sub("Server", &col);
    lv_obj_t *r = row(col, "MCP server");
    s_srv_sw = lv_switch_create(r);
    lv_obj_add_event_cb(s_srv_sw, on_srv_sw, LV_EVENT_VALUE_CHANGED, NULL);
    s_srv_state = white_label(col);
    lv_obj_t *h = small_label(col);
    lv_obj_set_width(h, LV_PCT(100));
    lv_label_set_long_mode(h, LV_LABEL_LONG_WRAP);
    lv_label_set_text(h, "The server needs Wi-Fi all the time: switching it on also switches Wi-Fi on in Settings, "
                         "and Wi-Fi off in Settings switches the server off. "
                         "While the server is on the watch does not deep sleep: the screen only turns off. "
                         "Claude can ask you questions here: buttons or a typed answer.");

    s_conn = sub("Connection", &col);
    lv_obj_t *dr = row(col, "Direct HTTP (token)");
    s_direct_sw = lv_switch_create(dr);
    lv_obj_add_event_cb(s_direct_sw, on_direct_sw, LV_EVENT_VALUE_CHANGED, NULL);
    s_conn_lbl = white_label(col);
    lv_obj_t *tc = card(col);
    lv_obj_set_flex_flow(tc, LV_FLEX_FLOW_COLUMN);
    lv_obj_t *th = small_label(tc);
    lv_label_set_text(th, "TOKEN");
    s_conn_tok = lv_label_create(tc);
    lv_obj_set_width(s_conn_tok, LV_PCT(100));
    lv_obj_set_style_text_font(s_conn_tok, glass_font(48), 0);
    lv_obj_set_style_text_color(s_conn_tok, lv_color_hex(C_GOOD), 0);
    lv_obj_set_style_text_align(s_conn_tok, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_letter_space(s_conn_tok, 4, 0);
    s_conn_cmd = small_label(col);
    lv_obj_set_width(s_conn_cmd, LV_PCT(100));
    lv_label_set_long_mode(s_conn_cmd, LV_LABEL_LONG_WRAP);

    s_tools = sub("Tools", &col);
    for (int i = 0; i < mcp_tool_count(); i++) {
        if (!mcp_tool_has_row(i)) continue;  // e.g. live_listen_stop: part of "Live listening"
        lv_obj_t *tr = row(col, mcp_tool_title(i));
        lv_obj_t *sw = lv_switch_create(tr);
        if (mcp_tool_enabled(i)) lv_obj_add_state(sw, LV_STATE_CHECKED);
        lv_obj_add_event_cb(sw, on_tool_sw, LV_EVENT_VALUE_CHANGED, (void *)(intptr_t)i);
    }

    s_log = sub("Recent calls", &col);
    s_log_lbl = white_label(col);

    s_q = sub("Check messages", &col);
    lv_obj_t *qr = row(col, "Check on every wake-up");
    s_q_sw = lv_switch_create(qr);
    lv_obj_add_event_cb(s_q_sw, on_q_sw, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_t *qi = row(col, "Check every");
    s_q_dd = lv_dropdown_create(qi);
    lv_dropdown_set_options(s_q_dd, "1 min\n3 min\n5 min\n10 min\n15 min\n30 min\n60 min");
    lv_obj_set_width(s_q_dd, 150);
    for (int i = 0; i < N_QMIN; i++) if (Q_MIN[i] == queue_interval()) lv_dropdown_set_selected(s_q_dd, i);
    lv_obj_add_event_cb(s_q_dd, on_q_dd, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_t *qs = row(col, "Sleep between checks");
    s_q_slp = lv_switch_create(qs);
    lv_obj_add_event_cb(s_q_slp, on_q_slp, LV_EVENT_VALUE_CHANGED, NULL);
    s_q_slp_note = small_label(col);
    lv_obj_set_width(s_q_slp_note, LV_PCT(100));
    lv_label_set_long_mode(s_q_slp_note, LV_LABEL_LONG_WRAP);
    s_q_set = pill_button(col, LV_SYMBOL_OK "  Set timer", LV_PCT(100), 58);
    lv_obj_add_event_cb(s_q_set, on_q_set, LV_EVENT_CLICKED, NULL);
    s_q_cancel = pill_button(col, LV_SYMBOL_CLOSE "  Cancel timer", LV_PCT(100), 58);
    lv_obj_set_style_bg_color(s_q_cancel, lv_color_hex(0x5a1d1d), 0);
    lv_obj_add_event_cb(s_q_cancel, on_q_cancel, LV_EVENT_CLICKED, NULL);
    s_q_timer = white_label(col);
    lv_obj_set_width(s_q_timer, LV_PCT(100));
    lv_label_set_long_mode(s_q_timer, LV_LABEL_LONG_WRAP);
    sync_sleep();
    lv_obj_t *qn = pill_button(col, LV_SYMBOL_REFRESH "  Check messages now", LV_PCT(100), 58);
    lv_obj_add_event_cb(qn, on_q_now, LV_EVENT_CLICKED, NULL);
    s_q_lbl = white_label(col);
    lv_obj_t *qh = small_label(col);
    lv_obj_set_width(qh, LV_PCT(100));
    lv_label_set_long_mode(qh, LV_LABEL_LONG_WRAP);
    lv_label_set_text(qh, "On: every time the watch wakes up (raise your wrist or press BOOT) it switches Wi-Fi on and "
                          "looks for Claude Code questions waiting on the computer. While it stays awake with Wi-Fi on, "
                          "it looks again at the interval chosen above.");

    s_tok = sub("New token", &col);
    s_tok_big = lv_label_create(col);
    lv_obj_set_width(s_tok_big, LV_PCT(100));
    lv_obj_set_style_text_font(s_tok_big, glass_font(36), 0);
    lv_obj_set_style_text_color(s_tok_big, lv_color_hex(C_GOOD), 0);
    lv_obj_set_style_text_align(s_tok_big, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_letter_space(s_tok_big, 4, 0);
    lv_obj_add_flag(s_tok_big, LV_OBJ_FLAG_HIDDEN);
    s_tok_lbl = white_label(col);
    s_tok_btn = pill_button(col, "New token", LV_PCT(100), 58);
    lv_obj_add_event_cb(s_tok_btn, on_tok, LV_EVENT_CLICKED, NULL);
}

void ui_mcp_open(void)
{
    refresh();
    go(s_menu, true);
}

void ui_mcp_tick(lv_obj_t *act)
{
    static uint32_t n;
    if ((act == s_menu || act == s_srv || act == s_log || act == s_conn || act == s_q) && ++n % 5 == 0) refresh();
    if (act == s_bd && ++n % 5 == 0) bd_refresh();  // ~1 s
    if (act == s_cc && ++n % 5 == 0) cc_refresh();
}
