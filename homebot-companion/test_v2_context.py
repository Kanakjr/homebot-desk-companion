"""Unit tests for HomeBot Companion UI v2 context engine, agents, and extended stats."""
import unittest
from agents import AgentRegistry
from context import ContextEngine
from stats import SysStats


class TestContextEngine(unittest.TestCase):
    def test_default_orbit(self):
        eng = ContextEngine()
        ctx = eng.decide({"front_app": "Safari", "idle_s": 0}, now=10.0, local_hour=14)
        self.assertEqual(ctx["face"], "orbit")
        self.assertEqual(ctx["app"], "SAFARI")
        self.assertFalse(ctx["pin"])

    def test_film_switches_immediately(self):
        eng = ContextEngine()
        ctx = eng.decide({"np": {"state": "playing", "title": "Dune"}}, now=10.0, local_hour=21)
        self.assertEqual(ctx["face"], "film")

    def test_agent_waiting_pins_crew_immediately(self):
        eng = ContextEngine()
        ctx = eng.decide({"agent_waiting": True, "agent_active": True}, now=10.0, local_hour=14)
        self.assertEqual(ctx["face"], "crew")
        self.assertTrue(ctx["pin"])

    def test_non_urgent_face_respects_5s_hold(self):
        eng = ContextEngine()
        ctx1 = eng.decide({"agent_active": True}, now=10.0, local_hour=14)
        self.assertEqual(ctx1["face"], "orbit")  # still holding
        ctx2 = eng.decide({"agent_active": True}, now=15.5, local_hour=14)
        self.assertEqual(ctx2["face"], "crew")   # switched after 5 s

    def test_lock_overrides_non_pinned_context(self):
        eng = ContextEngine()
        eng.set_lock("orbit")
        ctx = eng.decide({"agent_active": True}, now=20.0, local_hour=14)
        self.assertEqual(ctx["face"], "orbit")
        # Pinned waiting event still breaks through lock
        ctx2 = eng.decide({"agent_waiting": True}, now=21.0, local_hour=14)
        self.assertEqual(ctx2["face"], "crew")
        self.assertTrue(ctx2["pin"])

    def test_build_and_spotify_rules(self):
        eng = ContextEngine()
        eng.on_build({"op": "start", "project": "homebot-bot", "pct": 40}, now=10.0)
        eng.decide({"front_app": "Cursor"}, now=10.0, local_hour=14)
        ctx = eng.decide({"front_app": "Cursor"}, now=16.0, local_hour=14)
        self.assertEqual(ctx["face"], "build")
        self.assertEqual(ctx["payload"]["project"], "homebot-bot")

        ev = eng.on_build({"op": "done", "project": "homebot-bot"}, now=20.0)
        self.assertEqual(ev["kind"], "build_done")
        self.assertEqual(ev["mood"], "happy")

    def test_night_rule(self):
        eng = ContextEngine()
        eng.decide({"idle_s": 120}, now=10.0, local_hour=1)
        ctx = eng.decide({"idle_s": 120}, now=16.0, local_hour=1)
        self.assertEqual(ctx["face"], "night")

    def test_hot_and_ram_events(self):
        eng = ContextEngine()
        ev = eng.check_sys_events({"cpu": 95, "therm": 2, "ram": 50}, now=200.0)
        self.assertIsNotNone(ev)
        self.assertEqual(ev["kind"], "hot")
        # Rate limited within 120s
        ev2 = eng.check_sys_events({"cpu": 95, "therm": 2, "ram": 95}, now=210.0)
        self.assertIsNone(ev2)


class TestAgentRegistry(unittest.TestCase):
    def test_hook_lifecycle(self):
        reg = AgentRegistry(claude_dir="/nonexistent-test-dir", gemini_dir="/nonexistent-test-dir")
        reg.on_hook({"hook_event_name": "SessionStart", "session_id": "s1", "cwd": "/tmp/homebot-bot"}, now=100)
        self.assertTrue(reg.has_active(now=110))
        reg.on_hook({
            "hook_event_name": "PreToolUse",
            "session_id": "s1",
            "cwd": "/tmp/homebot-bot",
            "tool_name": "Edit",
            "tool_input": {"file_path": "/tmp/homebot-bot/src/ui.cpp"},
        }, now=115)
        msg = reg.to_message(now=120)
        self.assertEqual(msg["sessions"][0]["step"], "Edit ui.cpp")

        pop = reg.on_hook({
            "hook_event_name": "Notification",
            "session_id": "s1",
            "cwd": "/tmp/homebot-bot",
            "message": "Claude needs permission for Bash",
        }, now=125)
        self.assertEqual(pop["kind"], "agent_waiting")
        self.assertEqual(len(reg.waiting_sessions(now=126)), 1)

        done_pop = reg.on_hook({"hook_event_name": "Stop", "session_id": "s1", "cwd": "/tmp/homebot-bot"}, now=140)
        self.assertEqual(done_pop["kind"], "agent_done")


class TestExtendedSysStats(unittest.TestCase):
    def test_sample_shape(self):
        s = SysStats().sample()
        self.assertEqual(s["t"], "sys")
        self.assertIn("net_down", s)
        self.assertIn("net_up", s)
        self.assertIn("disk", s)


if __name__ == "__main__":
    unittest.main()
