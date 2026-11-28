#!/bin/sh
# Claude Code PermissionRequest hook: asks on the watch (Allow / Deny / Ask in terminal)
# and prints the watch's decision. Prints nothing when the watch cannot be reached or
# "Ask in terminal" is chosen: Claude Code then asks in the terminal as usual.
# Give the hook a timeout of 180 s: the watch waits 150 s for an answer.
#   watch address: $MCPWATCH_HOST, else ~/.mcpwatch_ip; token: ~/.mcpwatch_token
host=${MCPWATCH_HOST:-$(cat "$HOME/.mcpwatch_ip" 2>/dev/null)}
tok=$(cat "$HOME/.mcpwatch_token" 2>/dev/null)
[ -n "$host" ] && [ -n "$tok" ] || exit 0
curl -sf -m 170 -H "Authorization: Bearer $tok" -H "Content-Type: application/json" \
    --data-binary @- "http://$host/hook/permission" || true
exit 0
