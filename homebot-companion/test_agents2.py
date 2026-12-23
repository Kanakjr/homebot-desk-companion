"""Agents 2.0: results, today's totals, real limits, and the board's message size."""
import asyncio
import json
import os
import subprocess
import sys
import tempfile
import time
import unittest

import agents
from agent_day import AgentDay
from agent_text import RESULT_MAX, summarize
from hookserver import HookServer

HERE = os.path.dirname(os.path.abspath(__file__))
NOON = time.mktime((2026, 12, 22, 12, 0, 0, 0, 0, -1))


def reg(**kw):
    return agents.AgentRegistry(claude_dir="/nonexistent-x", gemini_dir="/nonexistent-x", **kw)


def hook(r, ev, now, sid="s1", **kw):
    return r.on_hook({"hook_event_name": ev, "session_id": sid, "cwd": "/tmp/shop", **kw}, now=now)


class Summary(unittest.TestCase):
    def test_first_sentences_as_plain_ascii(self):
        self.assertEqual(summarize("## Done\n\n**Fixed** the `login` bug \u2014 it\u2019s [live](https://x.y/z) \u2705\n\nMore."),
                         "Fixed the login bug - it's live")
        self.assertEqual(summarize("```sh\nrm x\n```\n- All 42 tests pass."), "All 42 tests pass.")
        self.assertEqual(summarize(None), "")
        self.assertEqual(summarize("  \n"), "")

    def test_length_and_snake_case(self):
        out = summarize("Short start. " + "word " * 80)
        self.assertEqual(out, "Short start.")
        out = summarize("word " * 80)
        self.assertTrue(len(out) <= RESULT_MAX and out.endswith("..."))
        self.assertIn("run_all_tests", summarize("Renamed run_all_tests today."))

    def test_nothing_private_reaches_the_board(self):
        for text, bad in (("Key is sk-ant-api03-abcdefghijklmnop now", "abcdefgh"),
                          ("Set password: hunter2 and go", "hunter2"), ("API_KEY=qwerty99 saved", "qwerty99"),
                          ("The password is hunter2", "hunter2"), ("Header Bearer abcdef123456 used", "abcdef123456"),
                          ("Mailed joe.b@example.com", "example.com"), ("Board at 192.0.2.44:80", "192.0"),
                          ("See https://x.test/?t=1", "x.test"), ("Edited /Users/joe/work/app/main.py", "joe"),
                          ("Hash 9f86d081884c7d659a2feaa0c55ad015 ok", "9f86d081")):
            self.assertNotIn(bad, summarize(text), text)
        self.assertEqual(summarize("Edited /Users/joe/work/app/main.py"), "Edited main.py")


class Runs(unittest.TestCase):
    def test_result_duration_and_edits(self):
        r = reg()
        hook(r, "UserPromptSubmit", NOON)
        for f in ("a.py", "b.py", "a.py"):
            hook(r, "PreToolUse", NOON + 5, tool_name="Edit", tool_input={"file_path": f})
        ev = hook(r, "Stop", NOON + 252, last_assistant_message="Fixed it. 42 tests pass.", background_tasks=[{}])
        self.assertEqual(ev["text"], "shop finished \u00b7 4m")
        s = r.to_message(NOON + 300)["sessions"][0]
        self.assertEqual((s["result"], s["run_s"], s["edits"], s["ago_s"], s["bg"]), ("Fixed it. 42 tests pass.", 252, 2, 48, 1))
        hook(r, "Stop", NOON + 260, last_assistant_message="Fixed it.")
        self.assertEqual(r.to_message(NOON + 300)["today"]["runs"], 1)  # one prompt, one run
        hook(r, "UserPromptSubmit", NOON + 400)
        self.assertNotIn("result", r.to_message(NOON + 401)["sessions"][0])

    def test_idle_reminder_does_not_hide_a_result(self):
        r = reg()
        hook(r, "UserPromptSubmit", NOON)
        hook(r, "Stop", NOON + 10, last_assistant_message="Done.")
        self.assertIsNone(hook(r, "Notification", NOON + 70, notification_type="idle_prompt", message="waiting"))
        self.assertEqual(r.to_message(NOON + 71)["sessions"][0]["state"], "done")
        ev = hook(r, "Notification", NOON + 80, notification_type="permission_prompt", message="needs permission")
        self.assertEqual(ev["kind"], "agent_waiting")

    def test_waiting_comes_first_and_message_fits_the_board(self):
        r = reg()
        for i in range(6):
            sid = f"{i}-" + "x" * 36
            hook(r, "UserPromptSubmit", NOON + i, sid=sid, cwd="/tmp/" + "r" * 30)
            hook(r, "Stop", NOON + 10 + i, sid=sid, cwd="/tmp/" + "r" * 30, last_assistant_message="word " * 60)
        hook(r, "UserPromptSubmit", NOON + 1, sid="w")
        hook(r, "Notification", NOON + 2, sid="w", message="m" * 80)
        r.set_limits({"five_hour": {"used_percentage": 1, "resets_at": NOON + 999},
                      "seven_day": {"used_percentage": 2, "resets_at": NOON + 9999}}, NOON)
        r.day.commits = 123
        m = r.to_message(NOON + 20)
        self.assertEqual((m["sessions"][0]["id"], len(m["sessions"])), ("w", 4))
        self.assertLess(len(json.dumps(m, separators=(",", ":"))), 1500)
        self.assertTrue(all("result" in s for s in m["sessions"][1:3]))  # every row on screen keeps its result

    def test_three_finished_agents_all_keep_their_result(self):
        r = reg()
        for i in range(4):
            sid = f"{i}" * 36
            hook(r, "UserPromptSubmit", NOON, sid=sid, cwd="/tmp/homebot-desk-companion")
            hook(r, "Stop", NOON + 9000 + i, sid=sid, cwd="/tmp/homebot-desk-companion", last_assistant_message="word " * 60)
        m = r.to_message(NOON + 9100)
        self.assertTrue(all("result" in s for s in m["sessions"][:3]), [("result" in s) for s in m["sessions"]])
        self.assertLessEqual(len(json.dumps(m, separators=(",", ":"))), agents.MSG_MAX)


class Limits(unittest.TestCase):
    def test_unknown_until_a_real_figure_and_expires(self):
        r = reg()
        self.assertNotIn("limits", r.to_message(NOON))
        self.assertFalse(r.set_limits({"five_hour": {"used_percentage": 40}}, NOON))
        self.assertTrue(r.set_limits({"five_hour": {"used_percentage": 41.6, "resets_at": NOON + 7200}}, NOON))
        self.assertEqual(r.to_message(NOON)["limits"], {"five_hour": {"pct": 42, "reset_min": 120}})
        self.assertNotIn("limits", r.to_message(NOON + 1900))

    def test_limit_hit_in_a_transcript(self):
        with tempfile.TemporaryDirectory() as d:
            os.makedirs(d + "/projects/p")
            now = time.time()
            with open(d + "/projects/p/a.jsonl", "w") as f:
                for kind, reset in (("five_hour", now - 5), ("seven_day", now + 3600)):
                    f.write(json.dumps({"apiErrorParams": {"rate_limit_info": {
                        "status": "rejected", "resetsAt": reset, "rateLimitType": kind}}}) + "\n")
            r = agents.AgentRegistry(claude_dir=d, gemini_dir=d)
            r.scan_limit_hits(now)
            self.assertEqual(list(r.limits_message(now)), ["seven_day"])
            self.assertEqual(r.limits_message(now)["seven_day"]["pct"], 100)


class Day(unittest.TestCase):
    def test_hours_rollover_recap_and_restart(self):
        with tempfile.TemporaryDirectory() as d:
            p = d + "/day.json"
            a = AgentDay(p)
            a.add_run(NOON - 600, NOON + 1500, 3, "/tmp/x")  # 11:50 .. 12:25
            s = AgentDay(p).summary(NOON + 1600)
            self.assertEqual((s["runs"], s["mins"], s["edits"]), (1, 35, 3))
            self.assertEqual(s["hours"], "0" * 11 + "12" + "0" * 11)
            self.assertIsNone(a.recap_event(19, NOON))
            self.assertIsNone(a.recap_event(-1, NOON + 8 * 3600))
            self.assertEqual(a.recap_event(19, NOON + 8 * 3600)["text"], "Today: 1 run, 35m")
            self.assertIsNone(AgentDay(p).recap_event(19, NOON + 9 * 3600))  # once a day, also after a restart
            self.assertEqual(a.summary(NOON + 86400)["runs"], 0)

    def test_commits_counted_once_across_worktrees(self):
        with tempfile.TemporaryDirectory() as d:
            g = lambda *c: subprocess.run(["git", "-C", d + "/r", *c], check=True, capture_output=True)
            os.mkdir(d + "/r")
            g("init", "-q"); g("config", "user.email", "me@x.test"); g("config", "user.name", "me")
            for i in range(2):
                g("commit", "-q", "--allow-empty", "--no-verify", "-m", str(i))
            g("commit", "-q", "--allow-empty", "--no-verify", "-m", "other", "--author=o <o@x.test>")
            g("worktree", "add", "-q", d + "/w")
            a, now = AgentDay(), time.time()
            for c in ("/r", "/w", "/gone"):
                a.add_run(now, now, 0, d + c)
            self.assertEqual(a.count_commits(now), 2)


class Scripts(unittest.IsolatedAsyncioTestCase):
    async def test_hook_and_statusline_reach_the_hub(self):
        got = []

        async def on(p):
            got.append(p)
        srv = HookServer(0, "tok", on, on, dict, None, on)
        srv.server = await asyncio.start_server(srv._handle, "127.0.0.1", 0)
        env = {**os.environ, "COMPANION_ENV": "/nonexistent", "COMPANION_HOOK_TOKEN": "tok",
               "COMPANION_HOOK_PORT": str(srv.server.sockets[0].getsockname()[1])}

        async def run(name, obj):
            p = await asyncio.create_subprocess_exec(sys.executable, f"{HERE}/bin/{name}", env=env,
                                                     stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE)
            return (await p.communicate(json.dumps(obj).encode()))[0].decode()
        await run("hb-claude-hook", {"session_id": "s", "hook_event_name": "PreToolUse", "tool_name": "Write",
                                     "tool_input": {"file_path": "a.py", "content": "x" * 200000}})
        self.assertEqual(got[-1]["tool_input"], {"file_path": "a.py"})  # was lost over 64 KB; content never sent
        out = await run("hb-statusline", {"model": {"display_name": "Opus"}, "cwd": "/a/shop", "rate_limits": {
            "five_hour": {"used_percentage": 42, "resets_at": 9}}})
        self.assertEqual(out.strip(), "Opus | shop | 5h 42%")
        self.assertEqual(got[-1], {"five_hour": {"used_percentage": 42, "resets_at": 9}})
        srv.server.close()


if __name__ == "__main__":
    unittest.main()
