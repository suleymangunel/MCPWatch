#include "mcp_server.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "alert.h"
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "guard.h"
#include "nvs.h"
#include "power.h"
#include "ui.h"
#include "version.h"
#include "wifi_mgr.h"

static const char *TAG = "mcp";
static char s_token[24];

const char *mcp_token(void)
{
    if (s_token[0]) return s_token;
    nvs_handle_t h;
    size_t len = sizeof(s_token);
    if (nvs_open(SETTINGS_NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        if (nvs_get_str(h, "mcp_tok", s_token, &len) != ESP_OK) {
            snprintf(s_token, sizeof(s_token), "%08lx%04lx", (unsigned long)esp_random(),
                     (unsigned long)(esp_random() & 0xffff));
            nvs_set_str(h, "mcp_tok", s_token);
            nvs_commit(h);
        }
        nvs_close(h);
    }
    return s_token;
}

static void fmt_time(int64_t t, char *out, size_t len)
{
    if (!t) { snprintf(out, len, "never"); return; }
    time_t tt = (time_t)t;
    struct tm tm;
    localtime_r(&tt, &tm);
    strftime(out, len, "%Y-%m-%d %H:%M:%S", &tm);
}

/* ---------- tools ---------- */

static cJSON *text_result(const char *text)
{
    cJSON *r = cJSON_CreateObject();
    cJSON *c = cJSON_AddArrayToObject(r, "content");
    cJSON *t = cJSON_CreateObject();
    cJSON_AddStringToObject(t, "type", "text");
    cJSON_AddStringToObject(t, "text", text);
    cJSON_AddItemToArray(c, t);
    return r;
}

static cJSON *tool_status(void)
{
    char buf[512], now[32];
    fmt_time(time(NULL), now, sizeof(now));
    power_status_t p = {0};
    bool pok = power_read(&p) == ESP_OK;
    wifi_mgr_status_t w;
    wifi_mgr_get_status(&w);
    bool um, us;
    guard_sensors(&um, &us);
    snprintf(buf, sizeof(buf),
             "{\"local_time\":\"%s\",\"timezone\":\"UTC+3\",\"battery_percent\":%d,\"charging\":%s,\"usb_power\":%s,"
             "\"wifi_rssi_dbm\":%d,\"ip\":\"%s\",\"guard_enabled\":%s,\"guard_running\":%s,\"motion_on\":%s,\"sound_on\":%s,"
             "\"uptime_s\":%lld,\"firmware\":\"%s\"}",
             now, pok && p.battery_present ? p.percent : -1, pok && p.charging ? "true" : "false",
             pok && p.usb_present ? "true" : "false", w.rssi, w.ip, guard_enabled() ? "true" : "false",
             guard_running() ? "true" : "false", um ? "true" : "false", us ? "true" : "false",
             esp_timer_get_time() / 1000000, FW_VERSION);
    return text_result(buf);
}

static cJSON *tool_activity(const cJSON *args)
{
    const cJSON *m = cJSON_GetObjectItem(args, "minutes");
    int minutes = cJSON_IsNumber(m) ? m->valueint : 60;
    gl_summary_t s = guard_summary(minutes);
    char lm[32], ls[32], buf[600];
    fmt_time(s.last_motion, lm, sizeof(lm));
    fmt_time(s.last_sound, ls, sizeof(ls));
    snprintf(buf, sizeof(buf),
             "{\"window_minutes\":%d,\"guard_running\":%s,\"minutes_with_motion\":%d,\"minutes_with_sound\":%d,"
             "\"events_in_window\":%d,\"last_motion\":\"%s\",\"last_sound\":\"%s\",\"motion_now\":%s,\"sound_now\":%s,"
             "\"note\":\"motion = Wi-Fi signal disturbance near the watch (people moving), sound = noise above the room's "
             "quiet level. History only covers the time the guard was running.\"}",
             s.minutes, guard_running() ? "true" : "false", s.motion_minutes, s.sound_minutes, s.events, lm, ls,
             s.motion_now ? "true" : "false", s.sound_now ? "true" : "false");
    return text_result(buf);
}

static cJSON *tool_events(const cJSON *args)
{
    const cJSON *l = cJSON_GetObjectItem(args, "limit");
    int limit = cJSON_IsNumber(l) ? l->valueint : 10;
    if (limit < 1) limit = 1;
    if (limit > 32) limit = 32;
    static gl_event_t ev[32];
    int n = guard_events(ev, limit);
    cJSON *arr = cJSON_CreateArray();
    for (int i = 0; i < n; i++) {
        char a[32];
        fmt_time(ev[i].start, a, sizeof(a));
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "type", ev[i].kind == GL_MOTION ? "motion" : "sound");
        cJSON_AddStringToObject(o, "start", a);
        cJSON_AddNumberToObject(o, "duration_s", (double)(ev[i].end - ev[i].start + 1));
        cJSON_AddNumberToObject(o, "strength_0_100", ev[i].peak);
        cJSON_AddItemToArray(arr, o);
    }
    char *s = cJSON_PrintUnformatted(arr);
    cJSON_Delete(arr);
    cJSON *r = text_result(n ? s : "[] (no events recorded)");
    free(s);
    return r;
}

static cJSON *tool_live(void)
{
    float m, mt, s, st;
    bool cal;
    guard_live(&m, &mt, &s, &st, &cal);
    float jit;
    uint32_t fr;
    guard_debug(&jit, &fr);
    bool um, us;
    guard_sensors(&um, &us);
    char buf[480];
    snprintf(buf, sizeof(buf),
             "{\"guard_running\":%s,\"motion_score\":%.2f,\"motion_threshold\":%.2f,\"sound_dbfs\":%.1f,"
             "\"sound_threshold_dbfs\":%.1f,\"motion_on\":%s,\"motion_calibrated\":%s,\"sound_on\":%s,\"sound_calibrated\":%s,\"csi_frames_per_window\":%lu,\"jitter_old_metric\":%.1f}",
             guard_running() ? "true" : "false", m, mt, s, st, um ? "true" : "false", cal ? "true" : "false",
             us ? "true" : "false", guard_sound_calibrated() ? "true" : "false", (unsigned long)fr, jit);
    return text_result(buf);
}

static cJSON *tool_message(const cJSON *args)
{
    const cJSON *t = cJSON_GetObjectItem(args, "text");
    const cJSON *v = cJSON_GetObjectItem(args, "vibrate");
    if (!cJSON_IsString(t)) return NULL;
    ui_notify(t->valuestring, !cJSON_IsFalse(v));
    return text_result("shown on the watch");
}

static cJSON *tool_set_guard(const cJSON *args)
{
    const cJSON *e = cJSON_GetObjectItem(args, "enabled");
    const cJSON *jm = cJSON_GetObjectItem(args, "motion");
    const cJSON *js = cJSON_GetObjectItem(args, "sound");
    if (!cJSON_IsBool(e) && !cJSON_IsBool(jm) && !cJSON_IsBool(js)) return NULL;
    bool um, us;
    guard_sensors(&um, &us);
    if (cJSON_IsBool(jm)) um = cJSON_IsTrue(jm);
    if (cJSON_IsBool(js)) us = cJSON_IsTrue(js);
    guard_set_sensors(um, us);
    if (cJSON_IsBool(e)) guard_set_enabled(cJSON_IsTrue(e));
    char buf[96];
    snprintf(buf, sizeof(buf), "guard %s, motion %s, sound %s", guard_enabled() ? "on" : "off", um ? "on" : "off",
             us ? "on" : "off");
    return text_result(buf);
}

static const char *TOOLS_JSON =
    "["
    "{\"name\":\"get_home_activity\",\"description\":\"Was there movement or noise at home? Summary of the watch's "
    "home guard (Wi-Fi motion sensing + microphone level) for the last N minutes.\",\"inputSchema\":{\"type\":\"object\","
    "\"properties\":{\"minutes\":{\"type\":\"integer\",\"description\":\"window, 1-1440, default 60\"}}}},"
    "{\"name\":\"get_recent_events\",\"description\":\"Recent home activity events (motion or sound) with start time, "
    "duration and strength, newest first.\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"limit\":{\"type\":"
    "\"integer\",\"description\":\"1-32, default 10\"}}}},"
    "{\"name\":\"get_live_levels\",\"description\":\"Current motion score and sound level with their thresholds.\","
    "\"inputSchema\":{\"type\":\"object\",\"properties\":{}}},"
    "{\"name\":\"get_watch_status\",\"description\":\"Watch time, battery, charging, Wi-Fi and guard state.\","
    "\"inputSchema\":{\"type\":\"object\",\"properties\":{}}},"
    "{\"name\":\"show_message\",\"description\":\"Show a short message on the watch screen (and vibrate).\","
    "\"inputSchema\":{\"type\":\"object\",\"properties\":{\"text\":{\"type\":\"string\"},\"vibrate\":{\"type\":"
    "\"boolean\",\"description\":\"default true\"}},\"required\":[\"text\"]}},"
    "{\"name\":\"set_guard\",\"description\":\"Turn the home guard and its sensors (Wi-Fi motion, microphone sound) "
    "on or off. Give only the fields to change.\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"enabled\":"
    "{\"type\":\"boolean\"},\"motion\":{\"type\":\"boolean\"},\"sound\":{\"type\":\"boolean\"}}}}"
    "]";

/* ---------- JSON-RPC ---------- */

static esp_err_t send_json(httpd_req_t *req, cJSON *o)
{
    char *s = cJSON_PrintUnformatted(o);
    httpd_resp_set_type(req, "application/json");
    esp_err_t e = httpd_resp_sendstr(req, s);
    free(s);
    return e;
}

static cJSON *rpc_error(const cJSON *id, int code, const char *msg)
{
    cJSON *r = cJSON_CreateObject();
    cJSON_AddStringToObject(r, "jsonrpc", "2.0");
    cJSON_AddItemToObject(r, "id", id ? cJSON_Duplicate(id, true) : cJSON_CreateNull());
    cJSON *e = cJSON_AddObjectToObject(r, "error");
    cJSON_AddNumberToObject(e, "code", code);
    cJSON_AddStringToObject(e, "message", msg);
    return r;
}

static cJSON *dispatch(const cJSON *req)
{
    const cJSON *id = cJSON_GetObjectItem(req, "id");
    const cJSON *method = cJSON_GetObjectItem(req, "method");
    const cJSON *params = cJSON_GetObjectItem(req, "params");
    if (!cJSON_IsString(method)) return rpc_error(id, -32600, "invalid request");
    const char *m = method->valuestring;
    if (!id) return NULL;  // notification (e.g. notifications/initialized): no answer

    cJSON *result = NULL;
    if (!strcmp(m, "initialize")) {
        const cJSON *pv = cJSON_GetObjectItem(params, "protocolVersion");
        result = cJSON_CreateObject();
        cJSON_AddStringToObject(result, "protocolVersion", cJSON_IsString(pv) ? pv->valuestring : "2025-06-18");
        cJSON *caps = cJSON_AddObjectToObject(result, "capabilities");
        cJSON_AddObjectToObject(caps, "tools");
        cJSON *info = cJSON_AddObjectToObject(result, "serverInfo");
        cJSON_AddStringToObject(info, "name", "amoled-watch");
        cJSON_AddStringToObject(info, "version", FW_VERSION);
        cJSON_AddStringToObject(result, "instructions",
                                "Tools of the user's ESP32-S3 watch. The home guard senses movement (Wi-Fi CSI) "
                                "and noise near the watch while it lies at home.");
    } else if (!strcmp(m, "ping")) {
        result = cJSON_CreateObject();
    } else if (!strcmp(m, "tools/list")) {
        result = cJSON_CreateObject();
        cJSON_AddItemToObject(result, "tools", cJSON_Parse(TOOLS_JSON));
    } else if (!strcmp(m, "tools/call")) {
        const cJSON *name = cJSON_GetObjectItem(params, "name");
        const cJSON *args = cJSON_GetObjectItem(params, "arguments");
        const char *n = cJSON_IsString(name) ? name->valuestring : "";
        ESP_LOGI(TAG, "tool %s", n);
        if (!strcmp(n, "get_watch_status")) result = tool_status();
        else if (!strcmp(n, "get_home_activity")) result = tool_activity(args);
        else if (!strcmp(n, "get_recent_events")) result = tool_events(args);
        else if (!strcmp(n, "get_live_levels")) result = tool_live();
        else if (!strcmp(n, "show_message")) result = tool_message(args);
        else if (!strcmp(n, "set_guard")) result = tool_set_guard(args);
        else return rpc_error(id, -32602, "unknown tool");
        if (!result) return rpc_error(id, -32602, "invalid arguments");
    } else {
        return rpc_error(id, -32601, "method not found");
    }
    cJSON *r = cJSON_CreateObject();
    cJSON_AddStringToObject(r, "jsonrpc", "2.0");
    cJSON_AddItemToObject(r, "id", cJSON_Duplicate(id, true));
    cJSON_AddItemToObject(r, "result", result);
    return r;
}

esp_err_t mcp_handle(httpd_req_t *req)
{
    char auth[64], want[48];
    snprintf(want, sizeof(want), "Bearer %s", mcp_token());
    if (httpd_req_get_hdr_value_str(req, "Authorization", auth, sizeof(auth)) != ESP_OK || strcmp(auth, want)) {
        httpd_resp_set_status(req, "401 Unauthorized");
        return httpd_resp_sendstr(req, "token required");
    }
    if (req->method != HTTP_POST) {  // no server-initiated stream (SSE)
        httpd_resp_set_status(req, "405 Method Not Allowed");
        return httpd_resp_sendstr(req, "");
    }
    if (req->content_len <= 0 || req->content_len > 8192) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "");
    }
    char *body = heap_caps_malloc(req->content_len + 1, MALLOC_CAP_SPIRAM);
    if (!body) return ESP_ERR_NO_MEM;
    int got = 0;
    while (got < (int)req->content_len) {
        int r = httpd_req_recv(req, body + got, req->content_len - got);
        if (r <= 0) { free(body); return ESP_FAIL; }
        got += r;
    }
    body[got] = 0;
    cJSON *in = cJSON_Parse(body);
    free(body);
    if (!in) {
        cJSON *e = rpc_error(NULL, -32700, "parse error");
        esp_err_t r = send_json(req, e);
        cJSON_Delete(e);
        return r;
    }

    cJSON *out;
    if (cJSON_IsArray(in)) {  // batch
        out = cJSON_CreateArray();
        const cJSON *it;
        cJSON_ArrayForEach(it, in) {
            cJSON *r = dispatch(it);
            if (r) cJSON_AddItemToArray(out, r);
        }
    } else {
        out = dispatch(in);
    }
    cJSON_Delete(in);
    if (!out || (cJSON_IsArray(out) && !cJSON_GetArraySize(out))) {
        if (out) cJSON_Delete(out);
        httpd_resp_set_status(req, "202 Accepted");  // only notifications
        return httpd_resp_send(req, NULL, 0);
    }
    esp_err_t e = send_json(req, out);
    cJSON_Delete(out);
    return e;
}
