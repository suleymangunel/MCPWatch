// Claude Code (terminal) status from its hooks, see cli_status.h.
#include "esp_attr.h"
#include "cli_status.h"

#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "mcp_server.h"

static const char *TAG = "cli";

enum { ST_IDLE, ST_WORKING, ST_WAITING, ST_DONE };

static SemaphoreHandle_t s_mux;
static int s_state = ST_IDLE;
static int64_t s_last_us;  // 0 = no event yet
static uint32_t s_events;
static char s_now[120];
static EXT_RAM_BSS_ATTR char s_entries[CLI_ENTRIES][120];
static int s_n;

#define WORKING_US (120 * 1000000LL)  // no event for this long: not shown as working any more
#define WAITING_US (600 * 1000000LL)

static void copy_dots(char *dst, size_t len, const char *src)
{
    size_t n = strlen(src);
    bool cut = n >= len;
    if (cut) {
        n = len - 4;
        while (n > 0 && ((unsigned char)src[n] & 0xC0) == 0x80) n--;  // do not cut a UTF-8 character
    }
    memcpy(dst, src, n);
    strcpy(dst + n, cut ? "..." : "");
    for (char *p = dst; *p; p++)
        if (*p == '\n' || *p == '\r' || *p == '\t') *p = ' ';  // one line on the watch
}

static const char *str_of(const cJSON *o, const char *k)
{
    const cJSON *v = cJSON_GetObjectItem(o, k);
    return cJSON_IsString(v) ? v->valuestring : NULL;
}

static const char *base_name(const char *p)
{
    const char *b = strrchr(p, '/');
    return b && b[1] ? b + 1 : p;
}

static void add_entry(const char *text)  // mutex held
{
    memmove(s_entries[1], s_entries[0], sizeof(s_entries[0]) * (CLI_ENTRIES - 1));
    copy_dots(s_entries[0], sizeof(s_entries[0]), text);
    if (s_n < CLI_ENTRIES) s_n++;
}

// "Bash: npm test", "Edit: main.c", "WebFetch: https://..."
static void tool_line(const cJSON *in, char *out, size_t len)
{
    const char *tool = str_of(in, "tool_name");
    const cJSON *ti = cJSON_GetObjectItem(in, "tool_input");
    const char *d = str_of(ti, "description");
    if (!d) d = str_of(ti, "command");
    if (!d && str_of(ti, "file_path")) d = base_name(str_of(ti, "file_path"));
    if (!d && str_of(ti, "notebook_path")) d = base_name(str_of(ti, "notebook_path"));
    if (!d) d = str_of(ti, "url");
    if (!d) d = str_of(ti, "query");
    if (!d) d = str_of(ti, "pattern");
    if (!d) d = str_of(ti, "prompt");
    snprintf(out, len, "%s%s%s", tool ? tool : "tool", d ? ": " : "", d ? d : "");
}

static void apply(const cJSON *in)
{
    const char *ev = str_of(in, "hook_event_name");
    if (!ev) return;
    char line[160];
    xSemaphoreTake(s_mux, portMAX_DELAY);
    s_last_us = esp_timer_get_time();
    s_events++;
    if (!strcmp(ev, "PreToolUse")) {
        tool_line(in, line, sizeof(line));
        s_state = ST_WORKING;
        copy_dots(s_now, sizeof(s_now), line);
        add_entry(line);
    } else if (!strcmp(ev, "PostToolUse") || !strcmp(ev, "SubagentStop")) {
        s_state = ST_WORKING;
    } else if (!strcmp(ev, "UserPromptSubmit")) {
        const char *p = str_of(in, "prompt");
        snprintf(line, sizeof(line), "> %s", p ? p : "");
        s_state = ST_WORKING;
        copy_dots(s_now, sizeof(s_now), "thinking");
        add_entry(line);
    } else if (!strcmp(ev, "Notification")) {
        const char *m = str_of(in, "message");
        s_state = ST_WAITING;
        copy_dots(s_now, sizeof(s_now), m ? m : "waiting for you");
        add_entry(s_now);
    } else if (!strcmp(ev, "Stop")) {
        s_state = ST_DONE;
        copy_dots(s_now, sizeof(s_now), "done");
        add_entry("done");
    } else if (!strcmp(ev, "SessionStart")) {
        s_state = ST_IDLE;
        copy_dots(s_now, sizeof(s_now), "session started");
    } else if (!strcmp(ev, "SessionEnd")) {
        s_state = ST_IDLE;
        copy_dots(s_now, sizeof(s_now), "session ended");
    }
    xSemaphoreGive(s_mux);
    ESP_LOGD(TAG, "%s", ev);
}

esp_err_t cli_event_handle(httpd_req_t *req)
{
    char auth[64], want[48];
    snprintf(want, sizeof(want), "Bearer %s", mcp_token());
    if (httpd_req_get_hdr_value_str(req, "Authorization", auth, sizeof(auth)) != ESP_OK || strcmp(auth, want)) {
        httpd_resp_set_status(req, "401 Unauthorized");
        return httpd_resp_sendstr(req, "token required");
    }
    if (!s_mux) s_mux = xSemaphoreCreateMutex();
    if (req->content_len <= 0 || req->content_len > 512 * 1024) {  // a Write hook carries the whole file
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "");
    }
    if (mcp_hook_covered_by_buddy(req)) {  // that Claude Desktop session is shown over Bluetooth already
        char buf[256];
        for (int left = req->content_len; left > 0;) {
            int r = httpd_req_recv(req, buf, left < (int)sizeof(buf) ? left : (int)sizeof(buf));
            if (r <= 0) break;
            left -= r;
        }
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{}");
    }
    char *body = heap_caps_malloc(req->content_len + 1, MALLOC_CAP_SPIRAM);
    if (!body) return ESP_ERR_NO_MEM;
    int got = 0;
    while (got < (int)req->content_len) {
        int r = httpd_req_recv(req, body + got, req->content_len - got);
        if (r <= 0) {
            free(body);
            return ESP_FAIL;
        }
        got += r;
    }
    body[got] = 0;
    cJSON *in = cJSON_Parse(body);
    free(body);
    if (in) {
        apply(in);
        cJSON_Delete(in);
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{}");  // no decision: Claude Code carries on as usual
}

bool cli_working(void)
{
    return s_state == ST_WORKING && s_last_us && esp_timer_get_time() - s_last_us < WORKING_US;
}

bool cli_waiting(void)
{
    return s_state == ST_WAITING && s_last_us && esp_timer_get_time() - s_last_us < WAITING_US;
}

void cli_view(cli_view_t *v)
{
    memset(v, 0, sizeof(*v));
    if (!s_mux || !s_last_us) return;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    v->seen = true;
    v->working = cli_working();
    v->waiting = cli_waiting();
    v->age_s = (uint32_t)((esp_timer_get_time() - s_last_us) / 1000000);
    v->events = s_events;
    strcpy(v->now, s_now);
    v->n_entries = s_n;
    memcpy(v->entries, s_entries, sizeof(s_entries));
    xSemaphoreGive(s_mux);
}
