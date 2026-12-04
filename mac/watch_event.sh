#!/bin/sh
# Claude Code hook (PreToolUse, UserPromptSubmit, Notification, Stop, SessionStart,
# SessionEnd): passes the hook's JSON to the watch, which shows what Claude is doing.
# Sent in the background and prints nothing, so Claude Code never waits for it and
# nothing is added to its context. Built-in tools only (sh, curl).
# The entrypoint (cli / claude-desktop / ...) goes along: inside Claude Desktop the watch
# ignores these events while Hardware Buddy (Bluetooth) already reports that session.
#   watch address: $MCPWATCH_HOST, else ~/.mcpwatch_ip; token: ~/.mcpwatch_token
host=${MCPWATCH_HOST:-$(cat "$HOME/.mcpwatch_ip" 2>/dev/null)}
tok=$(cat "$HOME/.mcpwatch_token" 2>/dev/null)
body=$(cat)
[ -n "$host" ] && [ -n "$tok" ] || exit 0
# The token goes to curl through file descriptor 3 (a here-document), not on its command line,
# so it never shows up in `ps` (printf is a shell built-in). Before it, the address is asked without
# the token: only the watch answers POST /mcp with "token required" (DHCP may have given the saved
# address to another device).
# The whole block runs in the background: Claude Code never waits for it.
(
  [ "$(curl -s -m 2 -X POST -d '{}' "http://$host/mcp" 2>/dev/null)" = "token required" ] || exit 0
  printf '%s' "$body" | curl -s -m 3 -H @/dev/fd/3 -H "Content-Type: application/json" \
    -H "X-Claude-Entrypoint: ${CLAUDE_CODE_ENTRYPOINT:-unknown}" \
    --data-binary @- "http://$host/hook/event" 3<<HDR
Authorization: Bearer $tok
HDR
) >/dev/null 2>&1 &
exit 0
