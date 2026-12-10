#include "psram_task.h"
#include "file_server.h"
#include "cli_status.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "lwip/sockets.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"
#include "mcp_server.h"
#include "storage.h"
#include "wifi_mgr.h"

static const char *TAG = "file_server";

extern const char index_html_start[] asm("_binary_index_html_start");
extern const char index_html_end[] asm("_binary_index_html_end");
extern const char walkie_html_start[] asm("_binary_walkie_html_start");
extern const char walkie_html_end[] asm("_binary_walkie_html_end");

#define IO_BUF   8192
#define MAX_LIST 400
#define MAX_HITS 200

static httpd_handle_t s_server;
static int s_refs;  // Files screen, Walkie and MCP each hold the server
static char s_pin[7];   // 6 digits (2026-12-05; was 4)
static char s_auth[64];          // expected "Basic ..." header
static char s_activity[96] = "Waiting for a browser";
static int64_t s_last_us;

static void activity(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void activity(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s_activity, sizeof(s_activity), fmt, ap);
    va_end(ap);
    s_last_us = esp_timer_get_time();
}

/* ---------- helpers ---------- */

// PIN-only login: the page asks for the PIN, /api/login sets a cookie.
// (HTTP Basic auth made the browser ask for a user name too.)
static char s_cookie[32];          // "wpin=<random token>"
#define MAX_FAILS   5
#define LOCK_US     (30 * 1000000LL)
#define N_CLIENTS   8
#define RECENT_US   (30 * 1000000LL)  // a wrong PIN this recent keeps the slot
#define GLOBAL_FAILS 20
#define GLOBAL_WIN_US (60 * 1000000LL)
static int64_t s_glob_win_us, s_glob_until_us;
static int s_glob_fails;

// The web server is shared (Files, Walkie, MCP). The file manager part - the page at "/"
// and the /api/ file calls - answers only while the Files app has it switched on.
static volatile bool s_files_on;
void file_server_set_files(bool on) { s_files_on = on; }
bool file_server_files_on(void) { return s_server && s_files_on; }

static esp_err_t files_off(httpd_req_t *req)
{
    httpd_resp_set_status(req, "503 Service Unavailable");
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    return httpd_resp_sendstr(req, "File server is off - start it in the Files app on the watch.");
}

// A wrong PIN counts the same everywhere: /api/login, and the "Basic watch:PIN" header on the
// file API, /api/auth and the microphone WebSocket. Counted per client address (2026-12-05): five
// wrong PINs lock that address for 30 s, so a device trying PINs does not lock out the owner; ~35 days
// on average for ONE address. Against many addresses taking turns (claude-collab 13): a slot that is
// locked or failed in the last 30 s is never given away - with a table full of those, a new address
// counts as locked - and a global budget: 20 wrong PINs from all addresses within 60 s lock everybody
// for 30 s (the owner only while such an attack goes on).
static struct {
    uint32_t ip;      // IPv4, network order; 0 = free slot
    uint8_t fails;
    int64_t until_us;
    int64_t seen_us;
} s_cl[N_CLIENTS];

static uint32_t client_ip(httpd_req_t *req)
{
    struct sockaddr_in6 a;
    socklen_t l = sizeof(a);
    if (getpeername(httpd_req_to_sockfd(req), (struct sockaddr *)&a, &l) != 0) return 0;
    if (a.sin6_family == AF_INET) return ((struct sockaddr_in *)&a)->sin_addr.s_addr;
    return a.sin6_addr.un.u32_addr[3];  // IPv4-mapped IPv6
}

static bool slot_busy(int i, int64_t now)  // must not be given to another address
{
    return s_cl[i].ip && (now < s_cl[i].until_us || (s_cl[i].fails && now - s_cl[i].seen_us < RECENT_US));
}

// the slot of this address; a new address takes the free / least recently seen slot that is not
// busy; -1 when every slot is busy (the caller then treats the address as locked)
static int client_slot(uint32_t ip)
{
    int64_t now = esp_timer_get_time();
    int pick = -1;
    for (int i = 0; i < N_CLIENTS; i++) {
        if (s_cl[i].ip == ip) return i;
        if (slot_busy(i, now)) continue;
        if (pick < 0 || s_cl[i].seen_us < s_cl[pick].seen_us) pick = i;
    }
    if (pick < 0) return -1;
    memset(&s_cl[pick], 0, sizeof(s_cl[pick]));
    s_cl[pick].ip = ip;
    return pick;
}

static void pin_failed(httpd_req_t *req)
{
    int64_t now = esp_timer_get_time();
    if (now - s_glob_win_us > GLOBAL_WIN_US) {  // the global budget: wrong PINs from everybody
        s_glob_win_us = now;
        s_glob_fails = 0;
    }
    if (++s_glob_fails >= GLOBAL_FAILS) {
        s_glob_fails = 0;
        s_glob_until_us = now + LOCK_US;
        ESP_LOGW(TAG, "%d wrong PINs within %d s: every address locked for %d s", GLOBAL_FAILS,
                 (int)(GLOBAL_WIN_US / 1000000), (int)(LOCK_US / 1000000));
    }
    int k = client_slot(client_ip(req));
    if (k < 0) return;  // no slot: this address is treated as locked anyway
    s_cl[k].seen_us = now;
    if (++s_cl[k].fails >= MAX_FAILS) {
        s_cl[k].fails = 0;
        s_cl[k].until_us = now + LOCK_US;
    }
}
static bool locked_out(httpd_req_t *req)
{
    int64_t now = esp_timer_get_time();
    if (now < s_glob_until_us) return true;
    uint32_t ip = client_ip(req);
    for (int i = 0; i < N_CLIENTS; i++)
        if (s_cl[i].ip == ip) return now < s_cl[i].until_us;
    for (int i = 0; i < N_CLIENTS; i++)
        if (!slot_busy(i, now)) return false;  // a slot would be free for it
    return true;  // the table is full of locked / failing addresses: a new one waits too
}
static void pin_good(httpd_req_t *req)
{
    uint32_t ip = client_ip(req);
    for (int i = 0; i < N_CLIENTS; i++)
        if (s_cl[i].ip == ip) s_cl[i].fails = 0;
}

// cookie or Basic header; a wrong Basic header is a failed PIN try
static bool pin_ok(httpd_req_t *req)
{
    char hdr[160];
    if (httpd_req_get_hdr_value_str(req, "Cookie", hdr, sizeof(hdr)) == ESP_OK && strstr(hdr, s_cookie)) {
        return true;
    }
    if (httpd_req_get_hdr_value_str(req, "Authorization", hdr, sizeof(hdr)) != ESP_OK) return false;
    if (locked_out(req)) return false;
    if (!strcmp(hdr, s_auth)) {
        pin_good(req);
        return true;  // still accepted for scripts (curl -u watch:PIN)
    }
    pin_failed(req);
    activity("Wrong PIN entered");
    return false;
}

static bool authorized(httpd_req_t *req)
{
    if (!s_files_on) {
        files_off(req);
        return false;
    }
    if (pin_ok(req)) return true;
    httpd_resp_set_status(req, "401 Unauthorized");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"error\":\"login\"}");
    return false;
}

static bool query(httpd_req_t *req, const char *key, char *out, size_t len);

static esp_err_t h_login(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/json");
    if (locked_out(req)) {
        httpd_resp_set_status(req, "429 Too Many Requests");
        return httpd_resp_sendstr(req, "{\"error\":\"Too many wrong PINs - wait 30 seconds\"}");
    }
    char pin[8] = "";
    query(req, "pin", pin, sizeof(pin));
    if (strcmp(pin, s_pin) != 0) {
        pin_failed(req);
        activity("Wrong PIN entered");
        httpd_resp_set_status(req, "403 Forbidden");
        return httpd_resp_sendstr(req, "{\"error\":\"Wrong PIN\"}");
    }
    pin_good(req);
    char set[sizeof(s_cookie) + 40];
    snprintf(set, sizeof(set), "%s; Path=/; HttpOnly; SameSite=Strict", s_cookie);
    httpd_resp_set_hdr(req, "Set-Cookie", set);
    activity("Browser logged in");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static void url_decode(char *s)
{
    char *o = s;
    for (; *s; s++, o++) {
        if (*s == '%' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2])) {
            char h[3] = {s[1], s[2], 0};
            *o = (char)strtol(h, NULL, 16);
            s += 2;
        } else if (*s == '+') {
            *o = ' ';
        } else {
            *o = *s;
        }
    }
    *o = 0;
}

// The query string and one path value as they arrive (URL-encoded: a Turkish letter is 6 bytes, so a path
// of STORAGE_PATH_MAX bytes can be 3x longer here). Static, in PSRAM: only the web server task uses them.
#define QUERY_MAX (STORAGE_PATH_MAX * 6 + 64)  // rename carries two paths
static EXT_RAM_BSS_ATTR char s_query[QUERY_MAX];

// Reads ?key=... (URL-decoded): 1 found, 0 missing, -1 too long for out (or the whole query too long).
// Too long must not count as missing: a cut-off path used to fall back to the volume's root.
static int query_ex(httpd_req_t *req, const char *key, char *out, size_t len)
{
    esp_err_t e = httpd_req_get_url_query_str(req, s_query, sizeof(s_query));
    if (e == ESP_ERR_HTTPD_RESULT_TRUNC) return -1;
    if (e != ESP_OK) return 0;
    e = httpd_query_key_value(s_query, key, out, len);
    if (e == ESP_ERR_HTTPD_RESULT_TRUNC) return -1;
    if (e != ESP_OK) return 0;
    url_decode(out);
    return 1;
}

static bool query(httpd_req_t *req, const char *key, char *out, size_t len)
{
    return query_ex(req, key, out, len) == 1;
}

static esp_err_t send_err(httpd_req_t *req, const char *status, const char *msg)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json");
    char b[160];
    snprintf(b, sizeof(b), "{\"error\":\"%s\"}", msg);
    return httpd_resp_sendstr(req, b);
}

// vol + path query -> absolute path on the VFS; mounts the volume. A missing path means the root;
// a path too long (encoded or decoded) is refused, never cut or taken as the root.
// why the last req_path failed (web server task only); goes into JSON by send_err as it is: no quotes
static const char *s_path_err = "bad path";

static bool req_path(httpd_req_t *req, const char *key, char *full, storage_vol_t *vol_out)
{
    static EXT_RAM_BSS_ATTR char rel[STORAGE_PATH_MAX * 3];  // URL-encoded until url_decode; web server task only
    char v[8];
    storage_vol_t vol;
    if (!query(req, "vol", v, sizeof(v)) || !storage_vol_from_str(v, &vol)) {
        s_path_err = "unknown volume (vol=sd or vol=flash)";
        return false;
    }
    int q = query_ex(req, key, rel, sizeof(rel));
    if (q < 0) {
        ESP_LOGW(TAG, "%s: path too long", key);
        s_path_err = "path too long";
        return false;
    }
    if (q == 0) strcpy(rel, "/");
    if (!storage_mount(vol)) {
        s_path_err = vol == VOL_SD ? "no SD card in the watch" : "the watch memory is not available";
        return false;
    }
    if (vol_out) *vol_out = vol;
    if (!storage_full_path(vol, rel, full)) {
        s_path_err = strstr(rel, "..") ? "a path must not contain .." : "path too long";
        return false;
    }
    return true;
}

static void json_str(char *out, size_t len, const char *s)
{
    size_t o = 0;
    for (; *s && o + 7 < len; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { out[o++] = '\\'; out[o++] = c; }
        else if (c < 0x20) o += snprintf(out + o, len - o, "\\u%04x", c);
        else out[o++] = c;
    }
    out[o] = 0;
}

/* ---------- handlers ---------- */

static esp_err_t h_logout(httpd_req_t *req)
{
    // only a logged-in browser may end the session (claude-collab 31 E7: anyone on the network could log it out)
    if (!authorized(req)) return ESP_OK;
    // a new session token: the old cookie stops working on the watch too, not only in this browser
    snprintf(s_cookie, sizeof(s_cookie), "wpin=%08lx%08lx", (unsigned long)esp_random(),
             (unsigned long)esp_random());
    httpd_resp_set_hdr(req, "Set-Cookie", "wpin=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict");
    httpd_resp_set_type(req, "application/json");
    activity("Browser logged out");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static esp_err_t h_index(httpd_req_t *req)
{
    if (!s_files_on) return files_off(req);
    activity("Browser connected");
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, index_html_start, index_html_end - index_html_start - 1);
}

// the watch's typeface for the web pages (TeX Gyre Adventor Bold, GUST font licence)
extern const uint8_t adv_otf_start[] asm("_binary_TeXGyreAdventor_Bold_otf_start");
extern const uint8_t adv_otf_end[] asm("_binary_TeXGyreAdventor_Bold_otf_end");
static esp_err_t h_font(httpd_req_t *req)
{
    httpd_resp_set_type(req, "font/otf");
    httpd_resp_set_hdr(req, "Cache-Control", "public, max-age=31536000");
    return httpd_resp_send(req, (const char *)adv_otf_start, adv_otf_end - adv_otf_start);
}

static esp_err_t h_info(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    storage_info_t sd, fl;
    storage_info(VOL_SD, &sd);
    storage_info(VOL_FLASH, &fl);
    char b[256];
    snprintf(b, sizeof(b),
             "{\"sd\":{\"mounted\":%s,\"total\":%llu,\"free\":%llu},"
             "\"flash\":{\"mounted\":%s,\"total\":%llu,\"free\":%llu}}",
             sd.mounted ? "true" : "false", sd.total_bytes, sd.free_bytes,
             fl.mounted ? "true" : "false", fl.total_bytes, fl.free_bytes);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, b);
}

static esp_err_t h_list(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    char dir[STORAGE_PATH_MAX];
    if (!req_path(req, "path", dir, NULL)) return send_err(req, "400 Bad Request", s_path_err);
    storage_entry_t *ents = heap_caps_malloc(sizeof(storage_entry_t) * MAX_LIST, MALLOC_CAP_SPIRAM);
    if (!ents) return send_err(req, "500 Internal Server Error", "no memory");
    int n = storage_list(dir, ents, MAX_LIST);
    if (n < 0) {
        free(ents);
        return send_err(req, "404 Not Found", "folder not found");
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_sendstr_chunk(req, "{\"entries\":[");
    char line[STORAGE_NAME_MAX * 2 + 96], name[STORAGE_NAME_MAX * 2];
    for (int i = 0; i < n; i++) {
        json_str(name, sizeof(name), ents[i].name);
        snprintf(line, sizeof(line), "%s{\"n\":\"%s\",\"d\":%d,\"s\":%lu,\"t\":%lld}", i ? "," : "", name,
                 ents[i].is_dir, (unsigned long)ents[i].size, (long long)ents[i].mtime);
        httpd_resp_sendstr_chunk(req, line);
    }
    httpd_resp_sendstr_chunk(req, "]}");
    free(ents);
    return httpd_resp_sendstr_chunk(req, NULL);
}

static esp_err_t h_download(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    char p[STORAGE_PATH_MAX];
    if (!req_path(req, "path", p, NULL)) return send_err(req, "400 Bad Request", s_path_err);
    FILE *f = fopen(p, "rb");
    if (!f) return send_err(req, "404 Not Found", "file not found");
    const char *name = strrchr(p, '/') ? strrchr(p, '/') + 1 : p;
    char disp[STORAGE_PATH_MAX + 40];
    snprintf(disp, sizeof(disp), "attachment; filename=\"%s\"", name);
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "Content-Disposition", disp);
    char *buf = heap_caps_malloc(IO_BUF, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    if (!buf) { fclose(f); return send_err(req, "500 Internal Server Error", "no memory"); }
    activity("Sending %s", name);
    size_t n;
    esp_err_t err = ESP_OK;
    while ((n = fread(buf, 1, IO_BUF, f)) > 0) {
        if ((err = httpd_resp_send_chunk(req, buf, n)) != ESP_OK) break;
        s_last_us = esp_timer_get_time();
    }
    fclose(f);
    free(buf);
    if (err == ESP_OK) {
        activity("Sent %s", name);
        return httpd_resp_send_chunk(req, NULL, 0);
    }
    activity("Download of %s aborted", name);
    return err;
}

static esp_err_t h_upload(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    char p[STORAGE_PATH_MAX], tmp[STORAGE_PATH_MAX + 12];
    storage_vol_t vol;
    if (!req_path(req, "path", p, &vol)) return send_err(req, "400 Bad Request", s_path_err);
    const char *name = strrchr(p, '/') + 1;
    if (!*name) return send_err(req, "400 Bad Request", "no file name");

    storage_info_t info;
    storage_info(vol, &info);
    if ((uint64_t)req->content_len > info.free_bytes) {
        return send_err(req, "507 Insufficient Storage", "not enough free space");
    }
    // write to "<name>.mcpw-part" and rename at the end: no half files after an abort. Names of our own
    // (claude-collab 31 E5): "<name>.part" / "<name>.old" could be the user's files and were overwritten.
    snprintf(tmp, sizeof(tmp), "%s.mcpw-part", p);
    FILE *f = fopen(tmp, "wb");
    if (!f) return send_err(req, "500 Internal Server Error", "cannot create file (folder missing?)");
    char *buf = heap_caps_malloc(IO_BUF, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    if (!buf) { fclose(f); remove(tmp); return send_err(req, "500 Internal Server Error", "no memory"); }

    size_t left = req->content_len, total = req->content_len;
    int last_pct = -1;
    bool ok = true;
    int stalls = 0;  // a browser that stopped sending must not hold the (single) server for ever
    while (left > 0) {
        int r = httpd_req_recv(req, buf, left < IO_BUF ? left : IO_BUF);
        if (r == HTTPD_SOCK_ERR_TIMEOUT && ++stalls < 4) continue;  // 15 s each
        if (r <= 0) { ok = false; break; }
        stalls = 0;
        if (fwrite(buf, 1, r, f) != (size_t)r) { ok = false; break; }
        left -= r;
        int pct = (int)((total - left) * 100 / (total ? total : 1));
        if (pct != last_pct) {
            last_pct = pct;
            activity("Receiving %s %d%%", name, pct);
        }
    }
    fclose(f);
    free(buf);
    if (!ok) {
        remove(tmp);
        activity("Upload of %s failed", name);
        return send_err(req, "500 Internal Server Error", "write failed or connection lost");
    }
    // replace an existing file without ever losing both: the old one steps aside first and is
    // put back if the new one cannot take its place (FAT rename does not overwrite)
    char old[STORAGE_PATH_MAX + 12];
    snprintf(old, sizeof(old), "%s.mcpw-old", p);
    struct stat st;
    bool had_old = stat(p, &st) == 0;
    if (had_old) {
        remove(old);
        if (!storage_rename(p, old)) {
            remove(tmp);
            return send_err(req, "500 Internal Server Error", "could not replace the existing file");
        }
    }
    if (!storage_rename(tmp, p)) {
        if (had_old) storage_rename(old, p);  // the old file is back
        remove(tmp);
        return send_err(req, "500 Internal Server Error", "rename failed (the old file was kept)");
    }
    if (had_old) remove(old);
    char sz[16];
    storage_human_size(total, sz, sizeof(sz));
    activity("Received %s (%s)", name, sz);
    ESP_LOGI(TAG, "upload %s %u bytes", p, (unsigned)total);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static esp_err_t h_mkdir(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    char p[STORAGE_PATH_MAX];
    if (!req_path(req, "path", p, NULL)) return send_err(req, "400 Bad Request", s_path_err);
    if (!storage_mkdir(p)) return send_err(req, "500 Internal Server Error", "cannot create folder");
    activity("Folder %s created", strrchr(p, '/') + 1);
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static esp_err_t h_delete(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    char p[STORAGE_PATH_MAX];
    storage_vol_t vol;
    if (!req_path(req, "path", p, &vol)) return send_err(req, "400 Bad Request", s_path_err);
    if (!strcmp(p, storage_root(vol))) return send_err(req, "400 Bad Request", "use Format to clear a whole card");
    if (!storage_remove(p)) return send_err(req, "500 Internal Server Error", "delete failed");
    activity("Deleted %s", strrchr(p, '/') + 1);
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static esp_err_t h_rename(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    char from[STORAGE_PATH_MAX], to[STORAGE_PATH_MAX];
    if (!req_path(req, "from", from, NULL) || !req_path(req, "to", to, NULL)) {
        return send_err(req, "400 Bad Request", s_path_err);
    }
    if (!storage_rename(from, to)) return send_err(req, "500 Internal Server Error", "rename failed (name exists?)");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

typedef struct {
    httpd_req_t *req;
    size_t root_len;
    int n;
} hits_t;

static void on_hit(const char *path, const storage_entry_t *e, void *ctx)
{
    hits_t *h = ctx;
    char p[STORAGE_PATH_MAX * 2], line[STORAGE_PATH_MAX * 2 + 64];
    json_str(p, sizeof(p), path + h->root_len);  // path relative to the volume
    snprintf(line, sizeof(line), "%s{\"p\":\"%s\",\"d\":%d,\"s\":%lu,\"t\":%lld}", h->n++ ? "," : "", p,
             e->is_dir, (unsigned long)e->size, (long long)e->mtime);
    httpd_resp_sendstr_chunk(h->req, line);
}

static esp_err_t h_search(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    char dir[STORAGE_PATH_MAX], q[STORAGE_NAME_MAX];
    storage_vol_t vol;
    if (!req_path(req, "path", dir, &vol)) return send_err(req, "400 Bad Request", s_path_err);
    if (!query(req, "q", q, sizeof(q))) return send_err(req, "400 Bad Request", "search text missing or too long");
    activity("Searching \"%s\"", q);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr_chunk(req, "{\"results\":[");
    hits_t h = {.req = req, .root_len = strlen(storage_root(vol))};
    int n = storage_search(dir, q, MAX_HITS, on_hit, &h);
    char tail[48];
    snprintf(tail, sizeof(tail), "],\"truncated\":%s}", n >= MAX_HITS ? "true" : "false");
    httpd_resp_sendstr_chunk(req, tail);
    return httpd_resp_sendstr_chunk(req, NULL);
}

/* Two-step format: step=1 returns a one-time code (valid 60 s) plus card
 * info, step=2 needs that code and confirm=FORMAT. */
static char s_fmt_code[8];
static int64_t s_fmt_expire_us;
static volatile bool s_fmt_task_running, s_fmt_whole;
static volatile int s_fmt_result;  // 0 none, 1 ok, -1 failed

static void fmt_task(void *arg)
{
    (void)arg;
    bool ok = storage_format_sd(s_fmt_whole ? SD_FMT_WHOLE : SD_FMT_QUICK);
    s_fmt_result = ok ? 1 : -1;
    if (ok) {
        storage_info_t in;
        storage_info(VOL_SD, &in);
        char tot[16];
        storage_human_size(in.total_bytes, tot, sizeof(tot));
        activity("SD card formatted (%s)", tot);
    } else {
        activity("SD format failed");
    }
    s_fmt_task_running = false;
    psram_task_end();
}

static psram_task_t s_fmt_task;  // stack in PSRAM, reused (psram_task.c)

static esp_err_t h_format(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    char step[4] = "", code[8] = "", confirm[12] = "", mode[8] = "quick";
    query(req, "step", step, sizeof(step));
    query(req, "mode", mode, sizeof(mode));
    httpd_resp_set_type(req, "application/json");
    if (!storage_mount(VOL_SD)) return send_err(req, "404 Not Found", "no SD card");
    storage_info_t in;
    if (!strcmp(step, "1")) {
        storage_info(VOL_SD, &in);
        storage_sd_layout_t lay;
        storage_sd_layout(&lay);
        snprintf(s_fmt_code, sizeof(s_fmt_code), "%04lu", (unsigned long)(esp_random() % 10000));
        s_fmt_expire_us = esp_timer_get_time() + 60 * 1000000LL;
        char big[320];
        snprintf(big, sizeof(big),
                 "{\"code\":\"%s\",\"total\":%llu,\"used\":%llu,\"card\":\"%s\",\"card_bytes\":%llu,"
                 "\"mbr\":%s,\"parts\":%d,\"fat_part\":%d,\"fat_bytes\":%llu}",
                 s_fmt_code, in.total_bytes, in.total_bytes - in.free_bytes, in.card_name, lay.card_bytes,
                 lay.has_mbr ? "true" : "false", lay.nparts, lay.fat_part, lay.fat_bytes);
        activity("Format requested from the browser");
        return httpd_resp_sendstr(req, big);
    }
    query(req, "code", code, sizeof(code));
    query(req, "confirm", confirm, sizeof(confirm));
    if (!s_fmt_code[0] || strcmp(code, s_fmt_code) || esp_timer_get_time() > s_fmt_expire_us) {
        s_fmt_code[0] = 0;
        return send_err(req, "403 Forbidden", "confirmation expired - start again");
    }
    if (strcmp(confirm, "FORMAT")) return send_err(req, "400 Bad Request", "confirmation text must be FORMAT");
    s_fmt_code[0] = 0;  // single use
    if (s_fmt_task_running) return send_err(req, "409 Conflict", "a format is already running");
    s_fmt_whole = !strcmp(mode, "whole");
    s_fmt_task_running = true;
    s_fmt_result = 0;
    activity(s_fmt_whole ? "Erasing whole SD card (browser)..." : "Quick format of SD card (browser)...");
    esp_err_t err = psram_task_start(&s_fmt_task, fmt_task, "web_format", 6144, 3, NULL);
    if (err != ESP_OK) {
        s_fmt_task_running = false;
        return err == ESP_ERR_INVALID_STATE ? send_err(req, "409 Conflict", "the last format is still ending, try again")
                                            : send_err(req, "503 Service Unavailable", "not enough memory on the watch, try again");
    }
    return httpd_resp_sendstr(req, "{\"started\":true}");
}

// progress / result of the format started from the browser
static esp_err_t h_format_status(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    httpd_resp_set_type(req, "application/json");
    char b[220];
    if (s_fmt_task_running) {
        int p = storage_format_progress();
        snprintf(b, sizeof(b), "{\"running\":true,\"pct\":%d}", p < 0 ? 0 : p);
        return httpd_resp_sendstr(req, b);
    }
    storage_info_t in;
    storage_info(VOL_SD, &in);
    storage_sd_layout_t lay;
    storage_sd_layout(&lay);
    snprintf(b, sizeof(b),
             "{\"running\":false,\"ok\":%s,\"total\":%llu,\"free\":%llu,\"card_bytes\":%llu,\"whole\":%s}",
             s_fmt_result > 0 ? "true" : "false", in.total_bytes, in.free_bytes, lay.card_bytes,
             s_fmt_whole ? "true" : "false");
    return httpd_resp_sendstr(req, b);
}

/* ---------- live audio (WebSocket) ---------- */

#define WS_MAX 4
static int s_ws_fd[WS_MAX] = {-1, -1, -1, -1};
static SemaphoreHandle_t s_ws_lock;

static void ws_add(int fd)
{
    xSemaphoreTake(s_ws_lock, portMAX_DELAY);
    int free_slot = -1;
    for (int i = 0; i < WS_MAX; i++) {
        if (s_ws_fd[i] == fd) { free_slot = -2; break; }
        if (s_ws_fd[i] < 0 && free_slot == -1) free_slot = i;
    }
    if (free_slot >= 0) s_ws_fd[free_slot] = fd;
    xSemaphoreGive(s_ws_lock);
}

int file_server_ws_clients(void)
{
    if (!s_server || !s_ws_lock) return 0;
    int n = 0;
    xSemaphoreTake(s_ws_lock, portMAX_DELAY);
    for (int i = 0; i < WS_MAX; i++) {
        if (s_ws_fd[i] >= 0 && httpd_ws_get_fd_info(s_server, s_ws_fd[i]) == HTTPD_WS_CLIENT_WEBSOCKET) n++;
    }
    xSemaphoreGive(s_ws_lock);
    return n;
}

void file_server_ws_broadcast(const void *data, size_t len)
{
    if (!s_server || !s_ws_lock) return;
    httpd_ws_frame_t f = {.final = true, .type = HTTPD_WS_TYPE_BINARY, .payload = (uint8_t *)data, .len = len};
    xSemaphoreTake(s_ws_lock, portMAX_DELAY);
    for (int i = 0; i < WS_MAX; i++) {
        int fd = s_ws_fd[i];
        if (fd < 0) continue;
        httpd_ws_client_info_t info = httpd_ws_get_fd_info(s_server, fd);
        esp_err_t e = info == HTTPD_WS_CLIENT_WEBSOCKET ? httpd_ws_send_frame_async(s_server, fd, &f) : ESP_FAIL;
        if (e != ESP_OK) {
            ESP_LOGW(TAG, "ws fd %d dropped (info %d, send %s)", fd, info, esp_err_to_name(e));
            s_ws_fd[i] = -1;  // browser went away
        }
    }
    xSemaphoreGive(s_ws_lock);
}

// ESP-IDF v6: the uri handler is NOT called for the handshake any more;
// pre/post handshake callbacks do the PIN check and register the listener.
static bool authorized_quiet(httpd_req_t *req) { return pin_ok(req); }

// "am I logged in?" for the walkie page: 200 / 401, also while the file manager is off
// (its /api/info answers 503 then, which the page took as "logged in" -> no sound)
static esp_err_t h_auth(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/json");
    if (authorized_quiet(req)) return httpd_resp_sendstr(req, "{\"ok\":true}");
    httpd_resp_set_status(req, "401 Unauthorized");
    return httpd_resp_sendstr(req, "{\"error\":\"login\"}");
}

static esp_err_t ws_pre_handshake(httpd_req_t *req)
{
    if (!authorized_quiet(req)) {
        ESP_LOGW(TAG, "ws handshake without PIN rejected");
        return ESP_FAIL;
    }
    if (file_server_ws_clients() >= WS_MAX) {  // a 5th listener would connect but get no sound
        ESP_LOGW(TAG, "ws handshake rejected: %d listeners already", WS_MAX);
        return ESP_FAIL;
    }
    return ESP_OK;
}

static esp_err_t ws_post_handshake(httpd_req_t *req)
{
    int fd = httpd_req_to_sockfd(req);
    ws_add(fd);
    ESP_LOGI(TAG, "ws listener fd %d connected", fd);
    activity("Browser listening to the walkie");
    return ESP_OK;
}

// frames from the browser are not used (listen only) - drain and drop them
static esp_err_t h_ws_audio(httpd_req_t *req)
{
    httpd_ws_frame_t f = {0};
    if (httpd_ws_recv_frame(req, &f, 0) != ESP_OK) return ESP_FAIL;
    if (!f.len) return ESP_OK;
    uint8_t *b = malloc(f.len);
    if (!b) return ESP_ERR_NO_MEM;
    f.payload = b;
    esp_err_t e = httpd_ws_recv_frame(req, &f, f.len);
    free(b);
    return e;
}

static esp_err_t h_walkie_page(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, walkie_html_start, walkie_html_end - walkie_html_start - 1);
}

/* ---------- control ---------- */

bool file_server_start(void)
{
    if (s_server) {
        s_refs++;
        return true;
    }
    snprintf(s_pin, sizeof(s_pin), "%06lu", (unsigned long)(esp_random() % 1000000));
    char cred[16];
    snprintf(cred, sizeof(cred), "watch:%s", s_pin);
    size_t olen = 0;
    strcpy(s_auth, "Basic ");
    mbedtls_base64_encode((unsigned char *)s_auth + 6, sizeof(s_auth) - 6, &olen,
                          (const unsigned char *)cred, strlen(cred));
    s_auth[6 + olen] = 0;
    snprintf(s_cookie, sizeof(s_cookie), "wpin=%08lx%08lx", (unsigned long)esp_random(),
             (unsigned long)esp_random());
    memset(s_cl, 0, sizeof(s_cl));
    s_glob_fails = 0;
    s_glob_win_us = s_glob_until_us = 0;

    storage_mount(VOL_FLASH);
    storage_mount(VOL_SD);

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 7680;  // measured: ~5.7 KB used by the MCP screenshot
    cfg.task_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;  // stack in PSRAM (2026-12-02)
    cfg.max_uri_handlers = 24;
    cfg.recv_wait_timeout = 15;
    cfg.send_wait_timeout = 15;
    cfg.lru_purge_enable = true;
    if (!s_ws_lock) s_ws_lock = xSemaphoreCreateMutex();
    for (int i = 0; i < WS_MAX; i++) s_ws_fd[i] = -1;
    if (httpd_start(&s_server, &cfg) != ESP_OK) {
        s_server = NULL;
        return false;
    }
    const httpd_uri_t uris[] = {
        {.uri = "/", .method = HTTP_GET, .handler = h_index},
        {.uri = "/api/login", .method = HTTP_POST, .handler = h_login},
        {.uri = "/api/logout", .method = HTTP_POST, .handler = h_logout},
        {.uri = "/api/info", .method = HTTP_GET, .handler = h_info},
        {.uri = "/api/list", .method = HTTP_GET, .handler = h_list},
        {.uri = "/api/download", .method = HTTP_GET, .handler = h_download},
        {.uri = "/api/upload", .method = HTTP_POST, .handler = h_upload},
        {.uri = "/api/mkdir", .method = HTTP_POST, .handler = h_mkdir},
        {.uri = "/api/delete", .method = HTTP_POST, .handler = h_delete},
        {.uri = "/api/rename", .method = HTTP_POST, .handler = h_rename},
        {.uri = "/api/search", .method = HTTP_GET, .handler = h_search},
        {.uri = "/api/format", .method = HTTP_POST, .handler = h_format},
        {.uri = "/api/format_status", .method = HTTP_GET, .handler = h_format_status},
        {.uri = "/walkie", .method = HTTP_GET, .handler = h_walkie_page},
        {.uri = "/font.otf", .method = HTTP_GET, .handler = h_font},
        {.uri = "/api/auth", .method = HTTP_GET, .handler = h_auth},
        {.uri = "/mcp", .method = HTTP_POST, .handler = mcp_handle},
        {.uri = "/mcp", .method = HTTP_GET, .handler = mcp_handle},
        {.uri = "/hook/permission", .method = HTTP_POST, .handler = mcp_hook_handle},
        {.uri = "/pair", .method = HTTP_POST, .handler = mcp_pair_handle},  // the token to a Mac, after Allow
        {.uri = "/hook/event", .method = HTTP_POST, .handler = cli_event_handle},  // Claude Code status
        {.uri = "/ws/audio", .method = HTTP_GET, .handler = h_ws_audio, .is_websocket = true,
         .ws_pre_handshake_cb = ws_pre_handshake, .ws_post_handshake_cb = ws_post_handshake},
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) {
        httpd_register_uri_handler(s_server, &uris[i]);
    }
    wifi_mgr_set_performance(true);
    s_refs = 1;
    activity("Waiting for a browser");
    ESP_LOGI(TAG, "started (the PIN is on the watch's screen, not in this log)");  // claude-collab 31 E6
    return true;
}

void file_server_stop(void)
{
    if (s_server && --s_refs > 0) return;  // someone else still needs it
    if (s_server) {
        httpd_stop(s_server);
        s_server = NULL;
        wifi_mgr_set_performance(false);
        ESP_LOGI(TAG, "stopped");
    }
}

bool file_server_running(void) { return s_server != NULL; }
const char *file_server_pin(void) { return s_pin; }
void file_server_activity(char *out, int len)
{
    int p = storage_format_progress();
    if (s_fmt_task_running && p >= 0) {
        snprintf(out, len, "%s %d%%", s_fmt_whole ? "Erasing whole SD card" : "Quick format", p);
    } else {
        strlcpy(out, s_activity, len);
    }
}
uint32_t file_server_last_activity_ms(void) { return (uint32_t)(s_last_us / 1000); }

// a file is being received or sent right now (for the watch face)
bool file_server_transferring(void)
{
    if (!s_server) return false;
    char a[96];
    file_server_activity(a, sizeof(a));
    return !strncmp(a, "Receiving", 9) || !strncmp(a, "Sending", 7);
}
