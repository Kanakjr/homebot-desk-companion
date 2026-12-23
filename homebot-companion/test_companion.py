"""Tests for the companion hub. Run: python3 -m unittest -v test_companion"""
import asyncio
import json
import os
import tempfile
import unittest

import companion


def cfg(**kw):
    c = companion.Config({"COMPANION_BOARD_TOKEN": "b-tok", "COMPANION_CINEMA_TOKEN": "c-tok",
                          "COMPANION_MDNS": "off", "COMPANION_PORT": "0"})
    for k, v in kw.items():
        setattr(c, k, v)
    return c


class Conn:
    def __init__(self, r, w):
        self.r, self.w = r, w

    def send(self, m):
        self.w.write((json.dumps(m) + "\n").encode())

    async def recv(self, t=None, timeout=2):
        while True:
            line = await asyncio.wait_for(self.r.readline(), timeout)
            if not line:
                return None
            m = json.loads(line)
            if t is None or m.get("t") == t:
                return m


class HubTest(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.hub = companion.Hub(cfg())
        self.server = await asyncio.start_server(self.hub.handle, "127.0.0.1", 0)
        self.port = self.server.sockets[0].getsockname()[1]

    async def asyncTearDown(self):
        self.server.close()
        await self.server.wait_closed()

    async def connect(self, role, token):
        r, w = await asyncio.open_connection("127.0.0.1", self.port)
        c = Conn(r, w)
        c.send({"t": "hello", "role": role, "token": token})
        await w.drain()
        return c

    async def test_wrong_token_is_rejected(self):
        c = await self.connect("board", "nope")
        self.assertIsNone(await c.recv())
        c = await self.connect("board", "c-tok")  # the cinema token is not a board token
        self.assertIsNone(await c.recv())

    async def test_board_gets_now_playing_and_sends_commands(self):
        board = await self.connect("board", "b-tok")
        self.assertEqual((await board.recv("np"))["state"], "idle")
        cin = await self.connect("cinema", "c-tok")
        cin.send({"t": "np", "title": "Film", "dur": 7200, "pos": 60, "state": "playing", "vol": 70})
        np = await board.recv("np")
        self.assertEqual((np["title"], np["state"], np["dur"]), ("Film", "playing", 7200.0))

        board.send({"t": "cmd", "a": "toggle"})
        cmd = await cin.recv("cmd")
        self.assertEqual(cmd["action"], "pause")
        self.assertEqual((await board.recv("np"))["state"], "paused")  # optimistic

        board.send({"t": "cmd", "a": "seek_rel", "v": 30})
        cmd = await cin.recv("cmd")
        self.assertEqual(cmd["action"], "seek")
        self.assertAlmostEqual(cmd["payload"]["timeMs"], 90000, delta=1500)

        board.send({"t": "cmd", "a": "vol", "v": 140})
        self.assertEqual((await cin.recv("cmd"))["payload"], {"volume": 100})

    async def test_skip_segments_reach_the_board_and_subs_toggle(self):
        board = await self.connect("board", "b-tok")
        await board.recv("np")
        cin = await self.connect("cinema", "c-tok")
        cin.send({"t": "np", "title": "Show", "dur": 3000, "pos": 61, "state": "playing",
                  "seg": [{"type": "intro", "start": 60.04, "end": 90}, {"type": "evil", "start": 0, "end": 1},
                          {"type": "recap", "start": 50, "end": 10}]})
        np = await board.recv("np")
        self.assertEqual(np["seg"], [{"type": "intro", "start": 60.0, "end": 90.0}])
        board.send({"t": "cmd", "a": "subs"})
        cmd = await cin.recv("cmd")
        self.assertEqual((cmd["action"], cmd["payload"]), ("key", {"key": "c"}))

    async def test_ambience_follows_playback_in_dry_run(self):
        cin = await self.connect("cinema", "c-tok")
        for state in ("playing", "paused", "playing", "idle"):
            cin.send({"t": "np", "title": "Film", "dur": 100, "pos": 1, "state": state})
            await cin.w.drain()
            await asyncio.sleep(0.05)
        self.assertEqual(self.hub.ambience.history,
                         [("movie", True), ("pause", True), ("movie", True), ("bright", True)])

    async def test_voice_state_reaches_the_board_and_junk_does_not(self):
        board = await self.connect("board", "b-tok")
        await board.recv("np")                      # connected and registered
        await self.hub.on_voice({"state": "rm -rf"})
        await self.hub.on_voice({"state": "listening", "extra": 1})
        self.assertEqual(await board.recv("voice"), {"t": "voice", "state": "listening"})

    async def test_cinema_leaving_means_idle(self):
        board = await self.connect("board", "b-tok")
        await board.recv("np")
        cin = await self.connect("cinema", "c-tok")
        cin.send({"t": "np", "title": "Film", "dur": 100, "pos": 1, "state": "playing"})
        self.assertEqual((await board.recv("np"))["state"], "playing")
        cin.w.close()
        self.assertEqual((await board.recv("np"))["state"], "idle")

    async def home(self, cin, **msg):
        cin.send({"t": "home", **msg})
        await cin.w.drain()
        await asyncio.sleep(0.05)

    async def play(self, cin, state):
        cin.send({"t": "np", "title": "Film", "dur": 100, "pos": 1, "state": state})
        await cin.w.drain()
        await asyncio.sleep(0.05)

    def lights(self, rgb=("light.lamp",)):
        """Ambience on, with HomeBot replaced by a recorder."""
        sent = []

        async def post(path, body):
            sent.append((path.split("/")[3], body))

        async def rgb_lights():
            return set(rgb)
        self.hub.cfg.ambience = True
        self.hub.cfg.lights = [("light.bulb", 100), ("light.lamp", 255)]
        self.hub.ambience.hb.post = post
        self.hub.ambience.hb.rgb_lights = rgb_lights
        return sent

    async def test_home_state_on_connect_and_auto_off_leaves_the_lights(self):
        sent = self.lights()
        cin = await self.connect("cinema", "c-tok")
        state = await cin.recv("home")
        self.assertEqual((state["available"], state["auto"], state["hold"]), (True, True, None))
        self.assertEqual([x["id"] for x in state["scenes"]], ["ambient", "warm", "red", "full", "off"])
        await self.home(cin, auto=False)
        self.assertFalse((await cin.recv("home"))["auto"])
        for st in ("playing", "paused", "idle"):
            await self.play(cin, st)
        self.assertEqual(sent, [])
        await self.play(cin, "playing")
        await self.home(cin, auto=True)  # back on mid-film: applies at once
        self.assertEqual(self.hub.ambience.current, "movie")
        self.assertEqual(len(sent), 2)

    async def test_a_scene_holds_through_pause_and_ends_with_the_viewing(self):
        sent = self.lights()
        cin = await self.connect("cinema", "c-tok")
        await self.play(cin, "playing")
        del sent[:]
        await self.home(cin, scene="red")
        self.assertEqual(sent, [("light.bulb", {"state": "off"}),
                                ("light.lamp", {"state": "on", "brightness": 102, "rgb_color": [255, 0, 0]})])
        del sent[:]
        for st in ("paused", "playing", "idle", "playing"):  # idle, playing: the next episode
            await self.play(cin, st)
        self.assertEqual((sent, self.hub.hold), ([], "red"))
        await self.play(cin, "idle")
        self.hub.idle_at -= companion.HOLD_GRACE_S + 1
        await self.play(cin, "playing")
        self.assertIsNone(self.hub.hold)
        # white again after red, not a dim red
        self.assertEqual(sent[1], ("light.lamp", {"state": "on", "brightness": 26, "color_temp_kelvin": 2700}))
        del sent[:]
        await self.play(cin, "paused")
        self.assertNotIn("color_temp_kelvin", sent[1][1])  # once is enough

    async def test_auto_levels_return_to_warm_white_after_any_other_colour(self):
        sent = self.lights()
        for scenes in (("red", "off"), ("full",), ("warm",), ("full", "off")):
            for scene in scenes:
                await self.hub.ambience.apply(scene)
            del sent[:]
            await self.hub.ambience.apply("movie")
            self.assertEqual(sent[1][1].get("color_temp_kelvin"), 2700, scenes)
        for scene in ("ambient", "off"):
            await self.hub.ambience.apply(scene)
        del sent[:]
        await self.hub.ambience.apply("movie")
        self.assertNotIn("color_temp_kelvin", sent[1][1])

    async def test_red_without_a_colour_light_changes_nothing(self):
        sent = self.lights(rgb=())
        cin = await self.connect("cinema", "c-tok")
        await self.home(cin, scene="red")
        await self.home(cin, scene="disco")
        self.assertEqual((sent, self.hub.hold), ([], None))

    def test_auto_switch_survives_a_restart(self):
        with tempfile.TemporaryDirectory() as d:
            c = cfg(home_path=os.path.join(d, "home.json"))
            a = companion.Ambience(c, None)
            a.auto = False
            a.save()
            self.assertFalse(companion.Ambience(c, None).auto)

    def test_sys_stats_sample(self):
        s = companion.SysStats().sample()
        self.assertEqual(s["t"], "sys")
        for k in ("cpu", "ram", "disk"):
            self.assertIn(k, s)
            self.assertTrue(0 <= s[k] <= 100, (k, s[k]))
        if "therm" in s:
            self.assertIn(s["therm"], (0, 1, 2, 3))

    async def test_board_gets_sys_stats(self):
        self.hub.sys = {"t": "sys", "cpu": 12, "ram": 60, "disk": 91, "therm": 0}
        board = await self.connect("board", "b-tok")
        self.assertEqual((await board.recv("sys"))["disk"], 91)


class FocusBundleTest(unittest.TestCase):
    def test_hook_bundle_is_kept_and_focused(self):
        import agents
        from unittest import mock
        t = agents.AgentRegistry()
        t.on_hook({"session_id": "s1", "hook_event_name": "Notification", "cwd": "/x/repo",
                   "_term_bundle": "com.googlecode.iterm2"})
        self.assertEqual(t.sessions["s1"]["bundle"], "com.googlecode.iterm2")
        with mock.patch("agents.subprocess.run") as run:
            run.return_value = mock.Mock(returncode=0)
            self.assertTrue(t.focus_session("s1"))
            self.assertEqual(run.call_args[0][0], ["open", "-b", "com.googlecode.iterm2"])

    def test_bad_bundle_ignored(self):
        import agents
        t = agents.AgentRegistry()
        t.on_hook({"session_id": "s2", "hook_event_name": "Notification", "_term_bundle": "-a; rm -rf /"})
        self.assertNotIn("bundle", t.sessions["s2"])


if __name__ == "__main__":
    unittest.main()
