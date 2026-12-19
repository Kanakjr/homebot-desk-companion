"""Tests for the companion hub. Run: python3 -m unittest -v test_companion"""
import asyncio
import json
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

    async def test_cinema_leaving_means_idle(self):
        board = await self.connect("board", "b-tok")
        await board.recv("np")
        cin = await self.connect("cinema", "c-tok")
        cin.send({"t": "np", "title": "Film", "dur": 100, "pos": 1, "state": "playing"})
        self.assertEqual((await board.recv("np"))["state"], "playing")
        cin.w.close()
        self.assertEqual((await board.recv("np"))["state"], "idle")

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
