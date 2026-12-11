#pragma once
// The signatures between the watch and the Mac queue (HMAC-SHA256 with the MCP token as key).
// Kept apart from queue_client.c so that the very same code is tested on the host against the
// Python side (common/watch_queue.py: request_sig / answer_sig) - test/sign_test.c, test/sign_test.py.
//   request:  Authorization: MCPW-HMAC <ts> <hex HMAC(token, "<ts>\n<METHOD>\n<path>\n<body>")>
//   answer:   X-MCPWatch-Sig: <hex HMAC(token, "<request signature>\n<status>\n<body>")>
//   the watch's permission reply (2026-12-10, claude-collab 31 E1), the other way round: the Mac sends
//   X-MCPWatch-Nonce (32 hex, new for every request), the watch answers with
//   X-MCPWatch-Sig: <hex HMAC(token, "hook\n<nonce>\n<reason>\n<body>")>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// HMAC-SHA256 of head (hl bytes) followed by body (a C string, may be NULL); false if the key is
// longer than one block (64 bytes) or the hash failed
bool mcpw_hmac(const char *key, const void *head, size_t hl, const char *body, uint8_t out[32]);

// writes "MCPW-HMAC <ts> <64 hex>" (len >= 96 is enough)
void mcpw_request_auth(char *out, size_t len, const char *key, long long ts, const char *method,
                       const char *path, const char *body);

// true when sig_hex is the queue's signature of this answer to the request whose Authorization
// value was auth (compared in constant time)
bool mcpw_answer_ok(const char *key, const char *auth, int code, const char *body, const char *sig_hex);

// The Mac's requests to the watch (/mcp, /hook/*) are signed the same way as the watch's to the queue
// (2026-12-11, claude-collab 33): "MCPW-HMAC <ts> <hex HMAC(token, "<ts>\n<METHOD>\n<path>\n<body>")>".
// true when auth is exactly that for this request (constant time); *ts gets the time stamp
bool mcpw_request_ok(const char *key, const char *auth, const char *method, const char *path, const char *body,
                     long long *ts);
// the answer signature mcpw_answer_ok checks, made: hex HMAC(token, "<request signature>\n<status>\n<body>")
bool mcpw_answer_sig(const char *key, const char *auth, int code, const char *body, char hex[65]);

// true when nonce is the Mac's (exactly 32 hex digits)
bool mcpw_nonce_ok(const char *nonce);

// the watch's signature of its permission reply (reason may be NULL = ""); false if signing failed
bool mcpw_hook_sig(const char *key, const char *nonce, const char *reason, const char *body, char hex[65]);
