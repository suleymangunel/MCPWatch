#!/bin/sh
# Claude Code hook (PreToolUse, UserPromptSubmit, Notification, Stop, SessionStart,
# SessionEnd): passes the hook's JSON to the watch, which shows what Claude is doing.
# Sent in the background and prints nothing, so Claude Code never waits for it and
# nothing is added to its context. Built-in tools only (sh, /usr/bin/python3).
# The entrypoint (cli / claude-desktop / ...) goes along: inside Claude Desktop the watch
# ignores these events while Hardware Buddy (Bluetooth) already reports that session.
#   watch address: $MCPWATCH_HOST, else ~/.mcpwatch_ip; token: ~/.mcpwatch_token
host=${MCPWATCH_HOST:-$(cat "$HOME/.mcpwatch_ip" 2>/dev/null)}
tok=$(cat "$HOME/.mcpwatch_token" 2>/dev/null)
body=$(cat)
q="$(dirname "$0")/../common/watch_queue.py"
if [ -z "$tok" ]; then  # no token yet: pair in the background (the code comes as a notification, Allow on the watch)
    ( /usr/bin/python3 -I "$q" autopair >/dev/null 2>&1 & )
    exit 0
fi
[ -n "$host" ] || exit 0
# watch_queue.py event sends it, in the background (Claude Code never waits): only the fields the watch shows
# (a Write or Edit event carries the whole file), long texts cut, and the request SIGNED with the token
# (2026-12-11, a review) - the token itself never crosses the network. Before it, the address is asked
# without the token: only the watch answers POST /mcp with "token required" (DHCP may have given the saved
# address to another device). A 401 (New token on the watch) starts pairing again.
# The whole pipe goes to the background: a lone "cmd &" inside ( ) reads /dev/null, not the pipe (sh without
# job control), so from 2026-12-11 to 2026-12-13 every event reached the sender empty and none got to the watch.
printf '%s' "$body" | /usr/bin/python3 -I "$q" event >/dev/null 2>&1 &
exit 0
