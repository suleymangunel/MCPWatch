#!/bin/sh
# Claude Code PermissionRequest hook: asks on the watch (Allow / Deny / Ask in terminal)
# and prints the watch's decision. Prints nothing when the watch cannot be reached or
# "Ask in terminal" is chosen: Claude Code then asks in the terminal as usual.
# Give the hook a timeout of 180 s: the watch waits 150 s for an answer.
# Inside Claude Desktop (CLAUDE_CODE_ENTRYPOINT=claude-desktop) the watch answers "no
# decision" at once while Hardware Buddy is linked: Desktop then asks over Bluetooth, once.
#   watch address: $MCPWATCH_HOST, else ~/.mcpwatch_ip; token: ~/.mcpwatch_token
host=${MCPWATCH_HOST:-$(cat "$HOME/.mcpwatch_ip" 2>/dev/null)}
tok=$(cat "$HOME/.mcpwatch_token" 2>/dev/null)
[ -n "$host" ] && [ -n "$tok" ] || exit 0
curl -sf -m 170 -H "Authorization: Bearer $tok" -H "Content-Type: application/json" \
    -H "X-Claude-Entrypoint: ${CLAUDE_CODE_ENTRYPOINT:-unknown}" \
    --data-binary @- "http://$host/hook/permission" || true
exit 0
