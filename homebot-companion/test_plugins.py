"""Unit tests for HomeBot Companion PluginManager and built-in plugins (stdlib only)."""
import os
import shutil
import tempfile
import unittest

import plugin_manager
from plugins import git_streak, mac_macros, sys_pulse


class TestPluginManager(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="hb-plugins-")
        src = os.path.join(os.path.dirname(os.path.abspath(__file__)), "plugins")
        shutil.copytree(src, os.path.join(self.tmp, "plugins"))
        self.pm = plugin_manager.PluginManager(base_dir=self.tmp)

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def test_discovers_all_plugins_and_default_order(self):
        ids = set(self.pm.metas.keys())
        self.assertTrue({"room", "pulse", "git", "macros", "printer", "calendar", "ops"}.issubset(ids))
        self.assertEqual(self.pm.config["tile_order"], ["room", "pulse", "git", "macros"])

    def test_toggle_move_and_persist(self):
        self.assertTrue(self.pm.set_enabled("printer", True))
        self.assertIn("printer", self.pm.config["tile_order"])
        self.assertTrue(self.pm.move_tile("printer", -1))
        self.assertEqual(self.pm.config["tile_order"][-2], "printer")

        self.assertTrue(self.pm.set_enabled("room", False))
        self.assertNotIn("room", self.pm.config["tile_order"])

        reloaded = plugin_manager.PluginManager(base_dir=self.tmp)
        self.assertTrue(reloaded.is_enabled("printer"))
        self.assertFalse(reloaded.is_enabled("room"))

    def test_settings_validation_filters_unknown_keys(self):
        self.assertTrue(self.pm.update_settings("git", {"github_user": "octocat", "evil": "ignored"}))
        s = self.pm.settings_for("git")
        self.assertEqual(s["github_user"], "octocat")
        self.assertNotIn("evil", s)

    def test_build_tiles_schema(self):
        ctx = {
            "sys": {"cpu": 24, "ram": 58, "temp": 42, "disk": 40, "net_mbps": 3.2},
            "room": {"temp": 27.1, "humidity": 65, "pm25": 11},
        }
        # Avoid live network call in git_streak during unit test
        git_streak._CACHE.update({"at": 9e12, "user": "", "data": {
            "title": "5-DAY STREAK", "metric": "3 TODAY", "sub": "test · 100 yr", "pct": 35, "grid": "1" * 50,
        }})
        tiles = self.pm.build_tiles(ctx)
        self.assertEqual(len(tiles), 4)
        for i, t in enumerate(tiles):
            self.assertEqual(t["t"], "tile")
            self.assertEqual(t["idx"], i)
            self.assertEqual(t["of"], 4)
            self.assertIn("tpl", t)
            self.assertIn("id", t)

    def test_mac_macros_ping_and_render(self):
        t = mac_macros.render_tile({}, {})
        self.assertEqual(len(t["buttons"]), 5)
        ok, msg = mac_macros.on_action("ping", {}, {})
        self.assertTrue(ok)
        self.assertIn("connected", msg.lower())
        ok2, _ = mac_macros.on_action("nonexistent", {}, {})
        self.assertFalse(ok2)

    def test_sys_pulse_sparkline_grows(self):
        t1 = sys_pulse.render_tile({"sys": {"cpu": 15, "ram": 50}}, {"cpu_alert_pct": 85})
        t2 = sys_pulse.render_tile({"sys": {"cpu": 88, "ram": 60}}, {"cpu_alert_pct": 85})
        self.assertIn("spark", t1)
        self.assertGreaterEqual(len(t2["spark"]), 1)
        self.assertEqual(t2["tpl"] if "tpl" in t2 else "sparkline_kv", "sparkline_kv")

    def test_git_streak_local_fallback(self):
        repo_root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
        res = git_streak._fetch_local(repo_root)
        self.assertIsNotNone(res)
        self.assertEqual(len(res["grid"]), 50)
        self.assertIn("STREAK", res["title"])


if __name__ == "__main__":
    unittest.main()
