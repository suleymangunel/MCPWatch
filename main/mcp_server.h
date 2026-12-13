#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <time.h>
#include "esp_http_server.h"

// MCP (Model Context Protocol) server on the watch: POST /mcp on the web
// server, JSON-RPC 2.0, "Authorization: Bearer <token>" or, from the Mac scripts (2026-12-11), a signed
// "MCPW-HMAC <ts> <sig>" (mcpw_sign.h) so the token itself never crosses the network.

// Who may call /mcp and /hook/*: mcp_auth_start() before the body is read, mcp_auth_body() once it is
// (a signed request covers the body), mcp_auth_refuse() for the answer when either says no.
typedef enum { MCP_AUTH_NO, MCP_AUTH_BEARER, MCP_AUTH_SIGNED, MCP_AUTH_OK, MCP_AUTH_CLOCK, MCP_AUTH_DIRECT_OFF,
               MCP_AUTH_BUSY } mcp_auth_t;
// "Direct HTTP (token)", MCP > Connection (2026-12-11): a plain "Bearer <token>" is accepted only while it is on.
// Off by default: the Mac scripts sign instead, so the token crosses the network only at pairing. Remembered.
bool mcp_direct_http(void);
void mcp_set_direct_http(bool on);
mcp_auth_t mcp_auth_start(httpd_req_t *req);                     // NO, BEARER (done) or SIGNED (check the body)
mcp_auth_t mcp_auth_body(httpd_req_t *req, const char *body);    // OK, NO or CLOCK (time stamp too far off)
esp_err_t mcp_auth_refuse(httpd_req_t *req, mcp_auth_t why);
esp_err_t mcp_handle(httpd_req_t *req);
// Claude Code PermissionRequest hook endpoint: POST /hook/permission
esp_err_t mcp_hook_handle(httpd_req_t *req);
// Pairing: POST /pair hands the token to a Mac after Allow on the watch
esp_err_t mcp_pair_handle(httpd_req_t *req);
const char *mcp_token(void);   // created once and stored in NVS
bool mcp_token_is_short(void);  // an old 12-character token: New token makes a long one
void mcp_new_token(void);

// Service: on/off (remembered). Start/stop happen only in mcp_tick() from the
// main loop - never inside an MCP request (that would stop the server from
// its own handler and hang it).
void mcp_init(void);
void mcp_set_enabled(bool on);
bool mcp_enabled(void);
bool mcp_running(void);        // enabled, Wi-Fi up, server holding
void mcp_tick(void);

// Tools, each can be switched off from the watch
int mcp_tool_count(void);
const char *mcp_tool_name(int i);
const char *mcp_tool_title(int i);   // short text for the watch screen
bool mcp_tool_enabled(int i);
bool mcp_tool_has_row(int i);         // false: shares the row/switch of the tool before it
void mcp_tool_set_enabled(int i, bool on);

// Recent calls (newest first)
typedef struct {
    time_t when;
    char tool[24];
    bool ok;
} mcp_call_t;
int mcp_recent(mcp_call_t *out, int max);
// A Claude Code hook sent from inside Claude Desktop (header X-Claude-Entrypoint:
// claude-desktop) while Hardware Buddy is linked: Bluetooth covers that session, so the
// hook stays out (no second question, no double status).
bool mcp_hook_covered_by_buddy(httpd_req_t *req);
uint32_t mcp_call_count(void);
