"""Regression tests for sleeping-watch calls and user-scope bridge migration. Written by Codex."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "common"))
import watch_mcp_bridge as bridge
import watch_queue as queue


def choice(**arguments):
    msg = {"params": {"name": "ask_choice", "arguments": {"message": "Choose", **arguments}}}
    return bridge.via_queue(msg, 1)["result"]


class BridgeTest(unittest.TestCase):
    @patch.object(queue, "post_ask")
    def test_invalid_choices_never_enter_queue(self, post):
        for labels in (None, [], [""], [1], list("ABCDE")):
            with self.subTest(labels=labels):
                self.assertTrue(choice(buttons=labels)["isError"])
        post.assert_not_called()

    @patch.object(queue, "post_ask", return_value={"status": "timeout"})
    def test_screen_timeout_independent_of_delivery(self, post):
        result = choice(buttons=["OK"], timeout_seconds=10)
        req = post.call_args[0][0]
        self.assertEqual(req["timeout_s"], 86400)
        self.assertEqual(req["screen_timeout_s"], 10)
        self.assertEqual(result["structuredContent"], {"status": "timeout", "via": "queue"})

    def test_restore_registration_on_add_failure(self):
        old = {"type": "http", "url": "http://localhost/mcp", "headers": {"Authorization": "Bearer fixture"}}
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / ".claude.json").write_text(json.dumps({"mcpServers": {"watch": old}}))
            results = [subprocess.CompletedProcess([], code) for code in (0, 1, 0)]
            with patch.object(queue, "HOME", tmp), patch.dict(os.environ, CLAUDE_CONFIG_DIR=tmp):
                with patch.object(subprocess, "run", side_effect=results) as run:
                    ok, _ = queue.claude_code_add()
            self.assertFalse(ok)
            self.assertEqual([args[0][2] for args, _ in run.call_args_list], ["remove", "add", "add-json"])
            args, kwargs = run.call_args
            self.assertEqual(args[0][-1], "-")
            self.assertEqual(json.loads(kwargs["input"]), old)
            backup, = Path(tmp).glob(".mcpwatch-watch-before-bridge-*")
            self.assertEqual(json.loads(backup.read_text()), old)
            if os.name != "nt":  # Windows has no Unix modes: the file is in the user's own profile folder
                self.assertEqual(backup.stat().st_mode & 0o777, 0o600)


if __name__ == "__main__":
    unittest.main()
