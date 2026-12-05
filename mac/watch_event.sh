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
q="$(dirname "$0")/watch_queue.py"
if [ -z "$tok" ]; then  # no token yet: pair in the background (the code comes as a notification, Allow on the watch)
    ( /usr/bin/python3 -I "$q" autopair >/dev/null 2>&1 & )
    exit 0
fi
[ -n "$host" ] || exit 0
# The token goes to curl through file descriptor 3 (a here-document), not on its command line,
# so it never shows up in `ps` (printf is a shell built-in). Before it, the address is asked without
# the token: only the watch answers POST /mcp with "token required" (DHCP may have given the saved
# address to another device).
# The whole block runs in the background: Claude Code never waits for it.
(
  [ "$(curl -s -m 2 -X POST -d '{}' "http://$host/mcp" 2>/dev/null)" = "token required" ] || exit 0
  code=$(printf '%s' "$body" | curl -s -m 3 -o /dev/null -w '%{http_code}' -H @/dev/fd/3 \
    -H "Content-Type: application/json" -H "X-Claude-Entrypoint: ${CLAUDE_CODE_ENTRYPOINT:-unknown}" \
    --data-binary @- "http://$host/hook/event" 3<<HDR
Authorization: Bearer $tok
HDR
)
  # the watch refused the token (New token on the watch): pair again, in the background as well
  [ "$code" = 401 ] && /usr/bin/python3 -I "$q" autopair
) >/dev/null 2>&1 &
exit 0
