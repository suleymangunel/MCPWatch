"""Route one Codex PermissionRequest to MCPWatch. Empty output decision defers to Codex.

Written by Codex (OpenAI's coding agent). 2026-12-10, the user's rule (changed by Claude Code): a request over
1 KB is shown as its first and last ~0.5 KB with "..." between, and Allow is always offered (it used to be taken away
from a request that did not fit). Also by Claude Code: the watch must sign its answer (a review);
an unsigned one is not used and the question goes to the signed queue. 2026-12-12 (Claude Code): through the queue
(watch asleep) it waits QUEUE_WAIT_S, no longer 24 h: Codex shows no prompt of its own while the hook waits, and its
agent ended the "still running" command after about 3 minutes (seen with Codex 0.174 on macOS and 0.177 on Windows),
so the user could answer nowhere. After QUEUE_WAIT_S the hook ends with no decision, the question leaves the queue
and Codex asks in its terminal."""
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import watch_mcp_bridge as bridge

SCREEN_WAIT_S = 60
QUEUE_WAIT_S = 90  # watch asleep: wait this long for it to look at the queue, then Codex asks in the terminal


def permission(event):
    if event.get("hook_event_name") != "PermissionRequest":
        return {}
    tool = event.get("tool_name")
    args = event.get("tool_input")
    if not isinstance(tool, str) or not isinstance(args, dict) or not args:
        return {}
    message = bridge.wq.fit_message("Codex: %s\n%s\n%s" % (tool, event.get("cwd", ""), json.dumps(args, ensure_ascii=True)))
    buttons = ["Allow", "Deny", "Ask in terminal"]
    params = {"name": "ask_choice", "arguments": {"from_codex": True, "message": message, "buttons": buttons, "timeout_seconds": SCREEN_WAIT_S}}
    why = {}
    reply = bridge.forward({"jsonrpc": "2.0", "id": 1, "method": "tools/call", "params": params}, SCREEN_WAIT_S + 5, why,
                           signed=True)
    if reply is None and why.get("reason") in ("not_delivered", "unsigned"):
        answer = bridge.wq.post_ask({"type": "choice", "from_codex": True, "message": message, "buttons": buttons,
                                     "timeout_s": QUEUE_WAIT_S, "screen_timeout_s": SCREEN_WAIT_S, "pid": os.getpid()})
    elif reply:
        result = reply.get("result", {})
        if result.get("isError"):
            return {}
        answer = result.get("structuredContent") or {}
    else:
        return {}
    if answer.get("status") != "answered":
        return {}
    for label, behavior in (("Allow", "allow"), ("Deny", "deny")):
        if label in buttons and answer.get("button") == label and answer.get("index") == buttons.index(label):
            return {"hookSpecificOutput": {"hookEventName": "PermissionRequest", "decision": {"behavior": behavior}}}
    return {}


if __name__ == "__main__":
    bridge.wq.utf8_stdio()
    try:
        output = permission(json.load(sys.stdin))
    except (OSError, ValueError, TypeError, AttributeError, KeyError):
        output = {}
    print(json.dumps(output))
