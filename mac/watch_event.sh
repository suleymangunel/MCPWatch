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
( printf '%s' "$body" | curl -s -m 3 -H "Authorization: Bearer $tok" -H "Content-Type: application/json" \
    -H "X-Claude-Entrypoint: ${CLAUDE_CODE_ENTRYPOINT:-unknown}" \
    --data-binary @- "http://$host/hook/event" >/dev/null 2>&1 & )
exit 0
