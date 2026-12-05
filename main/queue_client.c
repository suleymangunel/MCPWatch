#include "psram_task.h"
#include "esp_attr.h"
#include "queue_client.h"

#include <time.h>

#include "alert.h"

#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <strings.h>

#include "cJSON.h"
#include "mbedtls/md.h"
#include "psa/crypto.h"
#include <stdlib.h>
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/ip4_addr.h"
#include "lwip/sockets.h"
#include "file_server.h"
#include "mcp_server.h"
#include "mdns.h"
#include "nvs.h"
#include "settings.h"
#include "ui_ask.h"
#include "wifi_mgr.h"

static const char *TAG = "queue";

#define PORT          8765
#define DEFAULT_HOST  ""      // Mac mDNS name; empty = find the queue by UDP broadcast only
#define FIRST_WAIT_MS 12000   // after wake-up: up to 12 s for Wi-Fi + the first look
#define MIN_CHECK_MS  3000    // the queue answers in ~0.1 s: keep the "checking" blink visible this long

static bool s_enabled;
static bool s_suppress;  // this wake-up was not the user's (alarm timer): no automatic checks
static volatile bool s_round;
static volatile bool s_incoming;  // a question was fetched and is about to be shown (animation)  // a check is running (set before s_now is cleared)
// automatic checks (wake-up + interval while awake): the option on, and the user woke the watch
static bool auto_on(void) { return s_enabled && !s_suppress; }
static int s_interval_min = 1;     // look again every N minutes while Wi-Fi stays on (MCP menu)
static volatile bool s_busy = true;
static volatile bool s_checking;   // talking to the queue right now (for the blinking sign)
static volatile bool s_replied;    // an answer went out in this round (face shows REPLY SENT)
static int64_t s_check_start;      // us, when the current look began
// The watch face types its lines first: Wi-Fi starts when "4:WIFI" is written,
// the queue is looked at when "5:MCP SRV" is written. Fallback: GATE_FALLBACK_MS.
#define GATE_FALLBACK_MS 10000
static volatile bool s_gate_wifi, s_gate_mcp;
static volatile bool s_now;         // "Check now" pressed: look at once (even with the option off)
static volatile int64_t s_now_at;   // when it was pressed (give up if Wi-Fi does not come)
#define NOW_WIFI_WAIT_US (20 * 1000000LL)
static bool s_mdns_started;
static void min_check_time(void);
static char s_host[64] = DEFAULT_HOST;
static char s_status[64] = "-";
RTC_DATA_ATTR static int64_t s_last_check;  // epoch s of the last finished check (deep-sleep wakes)
static volatile bool s_silent;               // timed wake-up: no Morse, no blink delay, screen stays dark
RTC_DATA_ATTR static uint32_t s_cached_ip;   // survives deep sleep: no mDNS query next time

static void set_status(const char *s)
{
    snprintf(s_status, sizeof(s_status), "%s", s);
}

// "Where is the queue?" broadcast; the Mac script answers from its address.
static bool discover(esp_ip4_addr_t *out)
{
    int sk = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sk < 0) return false;
    int yes = 1;
    setsockopt(sk, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));
    struct timeval tv = {.tv_sec = 0, .tv_usec = 400000};
    setsockopt(sk, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons(8766), .sin_addr.s_addr = htonl(INADDR_BROADCAST)};
    bool ok = false;
    for (int i = 0; i < 4 && !ok; i++) {
        sendto(sk, "MCPWATCH-QUEUE?", 15, 0, (struct sockaddr *)&to, sizeof(to));
        char buf[32];
        struct sockaddr_in from;
        socklen_t fl = sizeof(from);
        int n = recvfrom(sk, buf, sizeof(buf) - 1, 0, (struct sockaddr *)&from, &fl);
        if (n > 0) {
            buf[n] = 0;
            if (!strncmp(buf, "MCPWATCH-QUEUE", 14)) {
                out->addr = from.sin_addr.s_addr;
                ok = true;
            }
        }
    }
    close(sk);
    return ok;
}

static bool resolve(char *ip, size_t len, bool fresh)
{
    if (s_cached_ip && !fresh) {
        esp_ip4_addr_t a = {.addr = s_cached_ip};
        snprintf(ip, len, IPSTR, IP2STR(&a));
        return true;
    }
    char name[64];
    snprintf(name, sizeof(name), "%s", s_host);
    char *dot = strstr(name, ".local");
    if (dot) *dot = 0;
    esp_ip4_addr_t addr = {0};
    // no Mac name set (the default): skip mDNS, find the queue by broadcast only
    esp_err_t e = name[0] ? mdns_query_a(name, 1500, &addr) : ESP_ERR_NOT_FOUND;
    if ((e != ESP_OK || !addr.addr) && discover(&addr)) {
        e = ESP_OK;
        ESP_LOGI(TAG, "queue found by broadcast");
    }
    if (e != ESP_OK || !addr.addr) {
        int32_t last = settings_get_i32("q_ip", 0);
        ESP_LOGW(TAG, "queue %s: %s%s", name[0] ? name : "(broadcast)", esp_err_to_name(e),
                 last ? ", using the last known address" : "");
        if (!last) return false;
        addr.addr = (uint32_t)last;
        snprintf(ip, len, IPSTR, IP2STR(&addr));
        return true;
    }
    s_cached_ip = addr.addr;
    settings_set_i32("q_ip", (int32_t)addr.addr);
    snprintf(ip, len, IPSTR, IP2STR(&addr));
    ESP_LOGI(TAG, "%s is %s", s_host[0] ? s_host : "queue", ip);
    return true;
}

/* Requests to the queue are signed, the token itself never goes over the network: a device
 * that answers the discovery broadcast (or listens) does not learn it.
 *   Authorization: MCPW-HMAC <unix time> <hex HMAC-SHA256(token, "<time>\n<METHOD>\n<path>\n<body>")>
 * The Mac accepts a time within 2 minutes and each signature once. If the watch's clock is off,
 * the Mac answers 401 with X-MCPWatch-Time and the watch retries once with that offset. */
static int64_t s_time_offset;  // queue time - our time, seconds (0 until the Mac corrects us)

// HMAC-SHA256 (RFC 2104) over head + body, built on the plain SHA-256 of mbedTLS (mbedTLS 4
// keeps its streaming HMAC functions private). The key (the token) is shorter than a block.
static bool sha256_parts(const uint8_t *a, size_t al, const void *b, size_t bl, const void *c, size_t cl,
                         uint8_t out[32])
{
    mbedtls_md_context_t ctx;
    mbedtls_md_init(&ctx);
    bool ok = mbedtls_md_setup(&ctx, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 0) == 0 &&
              mbedtls_md_starts(&ctx) == 0 && mbedtls_md_update(&ctx, a, al) == 0 &&
              (!bl || mbedtls_md_update(&ctx, b, bl) == 0) && (!cl || mbedtls_md_update(&ctx, c, cl) == 0) &&
              mbedtls_md_finish(&ctx, out) == 0;
    mbedtls_md_free(&ctx);
    return ok;
}

static bool hmac_sha256(const char *key, const char *head, size_t hl, const char *body, uint8_t out[32])
{
    size_t kl = strlen(key);
    if (kl > 64) return false;
    uint8_t ipad[64], opad[64], inner[32];
    for (int i = 0; i < 64; i++) {
        uint8_t k = i < (int)kl ? (uint8_t)key[i] : 0;
        ipad[i] = k ^ 0x36;
        opad[i] = k ^ 0x5c;
    }
    psa_crypto_init();  // mbedTLS 4: hashes run through PSA; does nothing after the first call
    return sha256_parts(ipad, 64, head, hl, body, body ? strlen(body) : 0, inner) &&
           sha256_parts(opad, 64, inner, 32, NULL, 0, out);
}

static void sign(char *out, size_t len, const char *method, const char *path, const char *post)
{
    long long ts = (long long)time(NULL) + s_time_offset;
    char head[160];
    int hl = snprintf(head, sizeof(head), "%lld\n%s\n%s\n", ts, method, path);
    const char *tok = mcp_token();
    uint8_t mac[32];
    bool ok = hmac_sha256(tok, head, hl, post, mac);
    if (!ok) memset(mac, 0, sizeof(mac));  // the Mac refuses it: like a wrong token
    int o = snprintf(out, len, "MCPW-HMAC %lld ", ts);
    for (int i = 0; i < 32 && o + 2 < (int)len; i++) o += snprintf(out + o, len - o, "%02x", mac[i]);
}

/* The queue's answer is signed too (2026-12-05): X-MCPWatch-Sig = hex HMAC-SHA256(token,
 * "<our request's signature>\n<status>\n<body>"). Bound to the request we just signed, so it cannot be
 * replayed and needs no clock. Without it a device answering the discovery broadcast could put its own
 * questions on the watch. Response headers come only through the event handler
 * (esp_http_client_get_header() reads the REQUEST headers - the clock fix below never worked with it). */
typedef struct {
    char sig[72];       // X-MCPWatch-Sig
} resp_hdr_t;

static esp_err_t on_http_event(esp_http_client_event_t *ev)
{
    resp_hdr_t *h = ev->user_data;
    if (ev->event_id == HTTP_EVENT_ON_HEADER && h && ev->header_key && ev->header_value) {
        if (!strcasecmp(ev->header_key, "X-MCPWatch-Sig")) strlcpy(h->sig, ev->header_value, sizeof(h->sig));
    }
    return ESP_OK;
}

static bool answer_signed(const char *auth, int code, const char *body, const char *sig)
{
    const char *req_sig = strrchr(auth, ' ');  // "MCPW-HMAC <ts> <hex>": our signature is the last part
    if (!req_sig || strlen(sig) != 64) return false;
    char head[96];
    int hl = snprintf(head, sizeof(head), "%s\n%d\n", req_sig + 1, code);
    uint8_t mac[32];
    if (hl <= 0 || hl >= (int)sizeof(head) || !hmac_sha256(mcp_token(), head, hl, body, mac)) return false;
    char hex[65];
    for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", mac[i]);
    uint8_t diff = 0;  // compare in constant time
    for (int i = 0; i < 64; i++) diff |= (uint8_t)(hex[i] ^ tolower((unsigned char)sig[i]));
    return diff == 0;
}

#define HTTP_UNSIGNED (-3)  // the answer did not carry the queue's signature: not our queue

// HTTP to the queue; returns status code, body (PSRAM, caller frees) for 200
static int http_once(const char *ip, const char *path, const char *post, char **body, bool *clock_fixed)
{
    char url[96], auth[112];
    snprintf(url, sizeof(url), "http://%s:%d%s", ip, PORT, path);
    sign(auth, sizeof(auth), post ? "POST" : "GET", path, post);
    resp_hdr_t hdr = {0};
    esp_http_client_config_t cfg = {.url = url, .timeout_ms = 4000, .event_handler = on_http_event,
                                    .user_data = &hdr, .method = post ? HTTP_METHOD_POST : HTTP_METHOD_GET};
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return -1;  // no memory for the client: like a lost connection
    esp_http_client_set_header(c, "Authorization", auth);
    if (post) esp_http_client_set_header(c, "Content-Type", "application/json");
    int code = -1;
    char *b = NULL;
    esp_err_t oe = esp_http_client_open(c, post ? strlen(post) : 0);
    if (oe != ESP_OK) ESP_LOGW(TAG, "%s: connect failed (%s)", path, esp_err_to_name(oe));
    if (oe == ESP_OK) {
        if (post) esp_http_client_write(c, post, strlen(post));
        int len = esp_http_client_fetch_headers(c);
        code = esp_http_client_get_status_code(c);
        if (len < 0 || code <= 0) {
            ESP_LOGW(TAG, "%s: no reply (headers %d, status %d)", path, len, code);
            code = -1;  // the Mac may have answered: treated like a lost connection
        }
        if (code == 401 && clock_fixed && hdr.sig[0]) {
            // the Mac's time, only from a 401 the queue signed for this very request (claude-collab 13):
            // body {"error":"clock","time":N}; an unsigned or foreign one is ignored
            char cb[96];
            int got = 0, r;
            while (got < (int)sizeof(cb) - 1 && (r = esp_http_client_read(c, cb + got, sizeof(cb) - 1 - got)) > 0)
                got += r;
            cb[got] = 0;
            const char *tp = strstr(cb, "\"time\":");
            long long mac_now = tp ? atoll(tp + 7) : 0;
            if (answer_signed(auth, 401, cb, hdr.sig) && mac_now > 1700000000LL) {  // retry once with it
                s_time_offset = mac_now - (long long)time(NULL);
                *clock_fixed = true;
                ESP_LOGW(TAG, "clock differs from the Mac by %lld s: signing with the Mac's time", s_time_offset);
            } else {
                ESP_LOGW(TAG, "%s: 401 with a clock that is not signed by the queue - ignored", path);
            }
        }
        if (code == 200 || code == 204) {
            int cap = code == 204 ? 0 : len > 0 ? len : 4096;
            if (cap > 8192) cap = 8192;
            b = heap_caps_malloc(cap + 1, MALLOC_CAP_SPIRAM);
            int got = 0, r;
            while (b && got < cap && (r = esp_http_client_read(c, b + got, cap - got)) > 0) got += r;
            if (b) b[got] = 0;
            if (!b || !answer_signed(auth, code, b, hdr.sig)) {
                ESP_LOGW(TAG, "%s: answer not signed by the queue - ignored", path);
                code = HTTP_UNSIGNED;
                free(b);
                b = NULL;
            }
        }
    }
    esp_http_client_cleanup(c);
    if (body && code == 200) *body = b;
    else free(b);
    return code;
}

static int http(const char *ip, const char *path, const char *post, char **body)
{
    bool fixed = false;
    int code = http_once(ip, path, post, body, &fixed);
    if (code == 401 && fixed) code = http_once(ip, path, post, body, NULL);  // signed with the Mac's time
    return code;
}

// A notice for the Mac's screen (POST /notice on the queue server, shown as a macOS
// notification). Needs Wi-Fi; finds the Mac like the queue checks do. Blocks up to a few s.
bool queue_post_notice(const char *title, const char *text)
{
    wifi_mgr_status_t st;
    wifi_mgr_get_status(&st);
    if (st.state != WIFI_MGR_CONNECTED) return false;
    char ip[16];
    if (!resolve(ip, sizeof(ip), false)) return false;
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "title", title);
    cJSON_AddStringToObject(o, "text", text);
    char *s = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    int code = s ? http(ip, "/notice", s, NULL) : -1;
    free(s);
    ESP_LOGI(TAG, "notice to the Mac: HTTP %d", code);
    return code == 200;
}

// A notice waiting for Wi-Fi: sent by the queue task (no extra task, no extra RAM),
// at once when Wi-Fi is up, otherwise when it comes back; dropped after 30 minutes.
static portMUX_TYPE s_notice_mux = portMUX_INITIALIZER_UNLOCKED;
static char s_notice_title[32], s_notice_text[160];
static int64_t s_notice_at, s_notice_try;

void queue_notice_later(const char *title, const char *text)
{
    taskENTER_CRITICAL(&s_notice_mux);
    strlcpy(s_notice_title, title, sizeof(s_notice_title));
    strlcpy(s_notice_text, text, sizeof(s_notice_text));
    s_notice_at = esp_timer_get_time();
    s_notice_try = 0;
    taskEXIT_CRITICAL(&s_notice_mux);
}

static void notice_tick(void)
{
    if (!s_notice_at) return;
    int64_t now = esp_timer_get_time();
    if (now - s_notice_at > 30 * 60 * 1000000LL) {  // too old to be news
        s_notice_at = 0;
        return;
    }
    if (s_notice_try && now - s_notice_try < 30 * 1000000LL) return;  // a failed try: again in 30 s
    wifi_mgr_status_t st;
    wifi_mgr_get_status(&st);
    if (st.state != WIFI_MGR_CONNECTED) return;
    char title[32], text[160];
    taskENTER_CRITICAL(&s_notice_mux);
    strcpy(title, s_notice_title);
    strcpy(text, s_notice_text);
    taskEXIT_CRITICAL(&s_notice_mux);
    s_notice_try = now;
    if (queue_post_notice(title, text)) s_notice_at = 0;
}

// true when the Mac has the answer; 3 tries (Wi-Fi is at full power while asking)
static bool answer(const char *ip, cJSON *a)
{
    char *s = cJSON_PrintUnformatted(a);
    int code = -1;
    for (int i = 0; i < 3 && code != 200 && code != 404; i++) {
        if (i) vTaskDelay(pdMS_TO_TICKS(700));
        code = http(ip, "/answer", s, NULL);
        ESP_LOGI(TAG, "answer try %d: %d", i + 1, code);
    }
    free(s);
    return code == 200;  // 404: the question expired on the Mac meanwhile
}

// While a queue question is on the watch: is it still wanted? A permission question that
// was answered in the terminal is "withdrawn" on the Mac (its hook ended): close it here.
static char s_watch_ip[16], s_watch_id[16];
static volatile bool s_watch_on;
static psram_task_t s_watch_t;      // stack in PSRAM, reused (psram_task.c)
static volatile bool s_watch_task;  // the watcher runs
static void withdraw_watch_task(void *arg)
{
    (void)arg;
    char path[48];
    snprintf(path, sizeof(path), "/state?id=%s", s_watch_id);
    while (s_watch_on) {
        for (int i = 0; i < 30 && s_watch_on; i++) vTaskDelay(pdMS_TO_TICKS(100));  // every 3 s
        if (!s_watch_on) break;
        char *body = NULL;
        int code = http(s_watch_ip, path, NULL, &body);
        bool gone = code == 200 && body && (strstr(body, "\"withdrawn\"") || strstr(body, "\"unknown\""));
        free(body);
        if (gone) {
            ESP_LOGI(TAG, "question %s withdrawn on the Mac: closed", s_watch_id);
            ui_ask_dismiss();
            break;
        }
    }
    s_watch_task = false;
    psram_task_end();
}

static void withdraw_watch(const char *ip, const char *id, bool on)
{
    if (on) {
        strlcpy(s_watch_ip, ip, sizeof(s_watch_ip));
        strlcpy(s_watch_id, id, sizeof(s_watch_id));
        s_watch_on = true;
        s_watch_task = true;
        if (!psram_task_start(&s_watch_t, withdraw_watch_task, "q_withdraw", 4096, 3, NULL)) s_watch_task = false;
    } else {
        s_watch_on = false;
        for (int i = 0; i < 60 && s_watch_task; i++) vTaskDelay(pdMS_TO_TICKS(100));  // an HTTP call may be running
    }
}

// one question from the queue; returns false when there is none / no queue
static bool handle_one(const char *ip)
{
    char *body = NULL;
    int code = http(ip, "/pending", NULL, &body);
    if (code == 204) {
        set_status("No waiting question");
        return false;
    }
    if (code != 200 || !body) {
        ESP_LOGW(TAG, "/pending: HTTP %d%s", code, code == 200 ? " (empty body)" : "");
        set_status(code == 401              ? "Queue: wrong token"
                   : code == HTTP_UNSIGNED ? "Queue: answer not signed (old watch_queue.py, or not your Mac)"
                                           : "Queue not reachable");
        free(body);
        if (code < 0) s_cached_ip = 0;  // Mac's address may have changed
        return false;
    }
    cJSON *q = cJSON_Parse(body);
    free(body);
    if (!q) return false;
    const cJSON *id = cJSON_GetObjectItem(q, "id"), *type = cJSON_GetObjectItem(q, "type");
    const cJSON *msg = cJSON_GetObjectItem(q, "message"), *btns = cJSON_GetObjectItem(q, "buttons");
    const cJSON *to = cJSON_GetObjectItem(q, "timeout_s"), *ph = cJSON_GetObjectItem(q, "placeholder");
    s_incoming = true;  // the background shows "message in" during the short wait below
    min_check_time();  // the sign blinks a little before the question appears
    int timeout = cJSON_IsNumber(to) ? to->valueint : 120;
    if (timeout > 300) timeout = 300;  // the watch would stay awake for it
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "id", cJSON_IsString(id) ? id->valuestring : "");
    ui_ask_result_t r;
    if (cJSON_IsString(type) && !strcmp(type->valuestring, "notify")) {  // shown, not waited for
        const cJSON *sec = cJSON_GetObjectItem(q, "seconds"), *quiet = cJSON_GetObjectItem(q, "quiet");
        bool shown = ui_ask_notify(cJSON_IsString(msg) ? msg->valuestring : "", cJSON_IsNumber(sec) ? sec->valueint : 15,
                               cJSON_IsTrue(quiet));
        r = shown ? UI_ASK_OK : UI_ASK_ERROR;
        if (shown) cJSON_AddBoolToObject(a, "shown", true);
    } else if (cJSON_IsString(type) && !strcmp(type->valuestring, "text")) {
        static EXT_RAM_BSS_ATTR char text[512];
        withdraw_watch(ip, cJSON_IsString(id) ? id->valuestring : "", true);
        r = ui_ask_text(cJSON_IsString(msg) ? msg->valuestring : "", cJSON_IsString(ph) ? ph->valuestring : "",
                        timeout, text, sizeof(text));
        withdraw_watch(ip, NULL, false);
        if (r == UI_ASK_OK) cJSON_AddStringToObject(a, "text", text);
    } else {
        const char *caps[UI_ASK_MAX_BUTTONS];
        int n = 0;
        const cJSON *b;
        cJSON_ArrayForEach(b, btns) if (n < UI_ASK_MAX_BUTTONS && cJSON_IsString(b)) caps[n++] = b->valuestring;
        if (!n) { caps[0] = "OK"; n = 1; }
        int idx = -1;
        withdraw_watch(ip, cJSON_IsString(id) ? id->valuestring : "", true);
        r = ui_ask_choice(cJSON_IsString(msg) ? msg->valuestring : "", caps, n, timeout, &idx);
        withdraw_watch(ip, NULL, false);
        if (r == UI_ASK_OK) cJSON_AddNumberToObject(a, "index", idx);
    }
    s_incoming = false;
    if (r == UI_ASK_CANCELLED) cJSON_AddBoolToObject(a, "cancelled", true);
    bool sent = false;
    if (r == UI_ASK_OK || r == UI_ASK_CANCELLED) {
        sent = answer(ip, a);
        if (sent) s_replied = true;
        set_status(sent ? "Answered" : "Answer not delivered (asked again next time)");
    } else {
        set_status(r == UI_ASK_TIMEOUT ? "Question timed out on the watch" : "Watch busy");
    }
    cJSON_Delete(a);
    cJSON_Delete(q);
    return sent;  // delivered: look for the next one
}

static bool check_once_inner(void);

// let the checking phase last MIN_CHECK_MS, so the blinking MCP sign is seen
static void min_check_time(void)
{
    if (s_silent) return;
    int64_t left_ms = MIN_CHECK_MS - (esp_timer_get_time() - s_check_start) / 1000;
    if (left_ms > 0) vTaskDelay(pdMS_TO_TICKS(left_ms));
}

static bool check_once(void)
{
    s_check_start = esp_timer_get_time();
    // Settings > System Sounds: Morse while looking for messages; on a timed (silent)
    // wake-up only with "Morse on timed checks" (off by default)
    if (!s_silent || settings_get_i32("snd_morse_t", 0)) alert_morse_async("CQ");
    // full Wi-Fi power for the whole round: in power save the reply to /pending could
    // be lost right after connecting, and the retry fetched the question a second time
    wifi_mgr_set_performance(true);
    s_replied = false;
    s_checking = true;
    bool r = check_once_inner();
    if (!s_replied && !s_silent) min_check_time();  // also when there was no question
    s_checking = false;
    s_last_check = time(NULL);
    return r;
}

static bool check_once_inner(void)
{
    char ip[20];
    if (!resolve(ip, sizeof(ip), false)) {
        set_status("Mac not found (mDNS)");
        ESP_LOGW(TAG, "Mac %s not found", s_host[0] ? s_host : "(broadcast)");
        return false;
    }
    ESP_LOGI(TAG, "looking at the queue on %s", ip);
    bool any = false;
    while (handle_one(ip)) any = true;
    if (s_cached_ip == 0 && resolve(ip, sizeof(ip), true)) {  // address changed: one more try
        while (handle_one(ip)) any = true;
    }
    return any;
}

void queue_gate_wifi(void)
{
    if (s_gate_wifi) return;
    s_gate_wifi = true;
    if (settings_get_wifi() || auto_on()) wifi_mgr_set_enabled(true);
    // mDNS must start before the connection completes: it hooks the "got IP" event
    if (s_enabled && !s_mdns_started && mdns_init() == ESP_OK) {
        mdns_hostname_set("mcpwatch");
        s_mdns_started = true;
    }
}

void queue_gate_mcp(void) { s_gate_mcp = true; }

static bool timed_due(void);

static void queue_task(void *arg)
{
    (void)arg;
    int64_t boot = esp_timer_get_time();
    int64_t start = 0;  // when the MCP gate opened
    bool first = true;
    while (true) {
        int64_t up_ms = (esp_timer_get_time() - boot) / 1000;
        if (!s_gate_wifi && up_ms > GATE_FALLBACK_MS) queue_gate_wifi();  // no watch face (display failed)
        if (!s_gate_mcp && up_ms > GATE_FALLBACK_MS) s_gate_mcp = true;
        if (!s_gate_mcp) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        if (!start) start = esp_timer_get_time();
        notice_tick();
        if (timed_due() && !s_now && !s_round) {  // the timer ran out while the watch is awake
            s_now_at = esp_timer_get_time();
            s_busy = true;
            wifi_mgr_set_enabled(true);
            s_now = true;
            ESP_LOGI(TAG, "timer due while awake: checking now");
        }
        wifi_mgr_status_t st;
        wifi_mgr_get_status(&st);
        if (s_now && st.state != WIFI_MGR_CONNECTED && esp_timer_get_time() - s_now_at > NOW_WIFI_WAIT_US) {
            set_status("Wi-Fi did not connect");
            s_now = false;
            s_busy = false;
        }
        if ((auto_on() || s_now) && st.state == WIFI_MGR_CONNECTED) {
            s_round = true;  // busy until the end of this round, also for a one-off check
            s_now = false;
            check_once();  // shows and answers every waiting question
            if (!file_server_running()) wifi_mgr_set_performance(false);  // asking switched it to full power
            if (!settings_get_wifi() && !file_server_running()) {
                // Wi-Fi was on only for the messages: off again until the next wake-up
                wifi_mgr_set_enabled(false);
                ESP_LOGI(TAG, "messages checked, Wi-Fi off again");
            }
            if (s_busy) ESP_LOGI(TAG, "done after wake-up: sleep timer runs again");
            s_busy = false;  // the whole job is done only now (answer sent, Wi-Fi off)
            s_round = false;
            first = false;
            // next look after the chosen interval (a changed choice counts at once)
            int64_t from = esp_timer_get_time();
            while ((esp_timer_get_time() - from) / 60000000 < s_interval_min && !s_now && !timed_due()) {
                notice_tick();
                vTaskDelay(pdMS_TO_TICKS(200));
            }
            // the interval is up. Wi-Fi was switched off after the last check (Settings has
            // it off): switch it on again for this check, like "Check messages now" - the
            // periodic check never ran before, it waited for a connection that never came
            if (!s_now && auto_on() && !settings_get_wifi()) {
                s_now_at = esp_timer_get_time();
                s_busy = true;
                wifi_mgr_set_enabled(true);
                s_now = true;
                ESP_LOGI(TAG, "interval up: Wi-Fi on for the message check");
            }
            continue;
        }
        if (first && !s_now && (!auto_on() || (esp_timer_get_time() - start) / 1000 > FIRST_WAIT_MS)) {
            if (auto_on()) set_status("Wi-Fi did not connect");
            s_busy = false;
            first = false;
        }
        vTaskDelay(pdMS_TO_TICKS(300));
    }
}

void queue_init(void)
{
    s_enabled = settings_get_flag("q_on");
    s_interval_min = settings_get_i32("q_int", 1);
    nvs_handle_t h;
    size_t len = sizeof(s_host);
    if (nvs_open(SETTINGS_NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_str(h, "q_host", s_host, &len);
        nvs_close(h);
    }
    // Wi-Fi and the first look wait for the watch face (queue_gate_wifi / queue_gate_mcp)
    xTaskCreateWithCaps(queue_task, "queue", 4608, NULL, 3, NULL, MALLOC_CAP_SPIRAM);  // stack in PSRAM
}

void queue_set_enabled(bool on)
{
    s_enabled = on;
    settings_set_flag("q_on", on);
    if (on) {
        s_gate_wifi = false;  // switched on from the menu: start now
        queue_gate_wifi();
        s_gate_mcp = true;
    }
}

bool queue_enabled(void) { return s_enabled; }
// a one-off check (button, timed wake) clears s_now when it starts: s_round keeps it busy
bool queue_busy(void) { return (auto_on() || s_now || s_round) && s_busy; }

void queue_suppress_auto(bool on) { s_suppress = on; }
bool queue_incoming(void) { return s_incoming; }

void queue_timer_restart(void) { s_last_check = time(NULL); }

// "Set timer" schedule: a check is due every interval counted from the last check (or
// from pressing Set timer) - also while the watch is awake, whatever "Check on every
// wake-up" says
static bool timed_due(void)
{
    if (!queue_sleep_enabled() || !s_last_check) return false;
    return time(NULL) >= s_last_check + (int64_t)queue_interval() * 60;
}

void queue_set_silent(bool on)
{
    s_silent = on;
    if (on) {  // timed wake: one check now, whatever "Check on every wake-up" says
        s_now_at = esp_timer_get_time();
        s_busy = true;
        s_now = true;
    }
}

int queue_sleep_min(void) { return settings_get_i32("dev_mode", 0) ? QUEUE_SLEEP_MIN_DEV : QUEUE_SLEEP_MIN; }
bool queue_sleep_allowed(void) { return queue_interval() >= queue_sleep_min(); }

void queue_dev_mode_off(void)
{
    if (!queue_sleep_allowed()) settings_set_i32("q_sleep", 0);
}
bool queue_sleep_enabled(void) { return queue_sleep_allowed() && settings_get_i32("q_sleep", 0); }
void queue_set_sleep(bool on) { settings_set_i32("q_sleep", on && queue_sleep_allowed()); }

int64_t queue_next_check_in(int64_t now)
{
    // independent of "Check on every wake-up": that one is only about the wake-ups
    // the user makes (wrist / BOOT); this is the timed check while sleeping
    if (!queue_sleep_enabled()) return -1;
    int64_t next = (s_last_check ? s_last_check : now) + (int64_t)queue_interval() * 60;
    return next - now < 60 ? 60 : next - now;
}

void queue_check_now(void)
{
    s_now_at = esp_timer_get_time();
    s_busy = true;  // keep the watch awake until this check is done
    s_gate_wifi = s_gate_mcp = true;
    wifi_mgr_set_enabled(true);  // switched off again after the check if Settings has it off
    set_status("checking now...");
    s_now = true;
}
// talking to the queue now (not while a question is open)
bool queue_checking(void) { return (s_enabled || s_checking) && s_checking && !ui_ask_active() && !s_replied; }
// answer sent, round still finishing (looking for a next question, Wi-Fi going off)
bool queue_replied(void) { return s_checking && s_replied && !ui_ask_active(); }
const char *queue_host(void) { return s_host; }
const char *queue_status(void) { return s_status; }

void queue_set_interval(int minutes)
{
    s_interval_min = minutes < 1 ? 1 : minutes;
    settings_set_i32("q_int", s_interval_min);
    if (s_interval_min < queue_sleep_min()) settings_set_i32("q_sleep", 0);  // only with 15 min or more (1 in Developer mode)
}

int queue_interval(void) { return settings_get_i32("q_int", 1); }  // also before queue_init (menu build)
