"""Route one Codex PermissionRequest to MCPWatch. Empty output decision defers to Codex.

Written by Codex (OpenAI's coding agent)."""
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import watch_mcp_bridge as bridge

SCREEN_WAIT_S = 60


def permission(event):
    if event.get("hook_event_name") != "PermissionRequest":
        return {}
    tool = event.get("tool_name")
    args = event.get("tool_input")
    if not isinstance(tool, str) or not isinstance(args, dict) or not args:
        return {}
    message = "Codex: %s\n%s\n%s" % (tool, event.get("cwd", ""), json.dumps(args, ensure_ascii=True))
    complete = len(message.encode()) <= 580
    buttons = ["Allow", "Deny", "Ask in terminal"] if complete else ["Ask in terminal", "Deny"]
    if not complete:
        message = message[:495] + "\nFull request in Codex."
    params = {"name": "ask_choice", "arguments": {"from_codex": True, "message": message, "buttons": buttons, "timeout_seconds": SCREEN_WAIT_S}}
    why = {}
    reply = bridge.forward({"jsonrpc": "2.0", "id": 1, "method": "tools/call", "params": params}, SCREEN_WAIT_S + 5, why)
    if reply is None and why.get("reason") == "not_delivered":
        answer = bridge.wq.post_ask({"type": "choice", "from_codex": True, "message": message, "buttons": buttons,
                                     "timeout_s": bridge.wq.PERMISSION_WAIT_S, "screen_timeout_s": SCREEN_WAIT_S, "pid": os.getpid()})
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
    try:
        output = permission(json.load(sys.stdin))
    except (OSError, ValueError, TypeError, AttributeError, KeyError):
        output = {}
    print(json.dumps(output))
