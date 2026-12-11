#!/bin/sh
# Claude Code PermissionRequest hook: asks on the watch (Allow / Deny / Ask in terminal).
# Claude Code shows its own prompt in the terminal at the same time; the first answer wins.
#   - watch reachable (Wi-Fi, MCP server on): the question appears at once
#   - otherwise: it goes to the queue and the watch brings it on its next check
#   - answered in the terminal: the question is withdrawn from the watch / the queue
# No time limit: give the hook a long timeout in ~/.claude/settings.json (86400 s).
# exec: the Python process takes this PID, so Claude Code ending the hook ends it too.
#   watch address: $MCPWATCH_HOST, else ~/.mcpwatch_ip; token: ~/.mcpwatch_token
exec /usr/bin/python3 -I "$(dirname "$0")/../common/watch_queue.py" permission
