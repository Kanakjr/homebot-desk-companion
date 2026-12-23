#!/usr/bin/env python3
"""HomeBot Companion: the hub between the round AMOLED board and the cinema player.

One TCP port (default 8345, LAN), newline-delimited JSON, one message per line. Clients say
who they are in their first line:

    {"t": "hello", "role": "board",  "token": "...", "fw": "...", "w": 466, "h": 466}
    {"t": "hello", "role": "cinema", "token": "..."}

The board token and the cinema token are separate and only work here, so the board no longer
needs HomeBot's all-powerful API key for movie mode.

  cinema -> hub   {"t": "np", "title", "sub", "kind", "poster", "dur", "pos", "state", "vol", "target",
                   "seg": [{"type": "intro" | "recap" | "credits", "start", "end"}]}   (skip markers, seconds)
                  {"t": "np", "state": "idle"}            (nothing playing)
  hub -> board    the same "np" (on change) and {"t": "tick", "pos", "state"} every 5 s,
                  {"t": "mood", "mood", "hold"}, {"t": "ping"},
                  {"t": "sys", "cpu", "ram", "disk", "therm"} every 5 s (Mac health, for the board's rings),
                  {"t": "theme", "accent", "accent2"} on a new Spotify cover (theme.py; accent null = default)
                  {"t": "voice", "state": "wake" | "listening" | "thinking" | "speaking" | "idle"}
                     (a voice assistant on this Mac posts it to the localhost hook server: POST /voice {"state"})
  board -> hub    {"t": "cmd", "a": "toggle" | "play" | "pause" | "seek" | "seek_rel" | "vol" | "next" | "subs", "v": n}
                  {"t": "amb", "preset": "movie" | "pause" | "bright" | "off"}, {"t": "event", "e": "pet"},
                  {"t": "pong"}
  cinema -> hub   {"t": "home", "auto": bool} | {"t": "home", "scene": "ambient" | "warm" | "red" | "full" | "off"}
  hub -> cinema   {"t": "home", "available", "auto", "hold": scene | null, "scenes": [{"id", "name"}]}
                  (on connect and on change: the cinema player's Home panel)
  hub -> cinema   {"t": "cmd", "action": "pause" | "resume" | "seek" | "setVolume" | "next" | "key", "payload": {...}}

Ambience (room lights through HomeBot) follows playback: dim on play, a little up on pause,
back up at the end. It is OFF by default and only logs what it would do until AMBIENCE=on and
AMBIENCE_LIGHTS are set in .env (see README.md).

From the cinema player's Home panel, "auto" switches that following off or on (kept in home.json),
and a scene holds until the viewing ends, so the next pause does not undo it.

Stdlib only. Advertises itself over Bonjour with macOS's dns-sd so the board can find it.
"""
import asyncio
import ctypes
import ctypes.util
import json
import logging
import os
import secrets
import shutil
import signal
import sys
import time
import subprocess
import urllib.request

from agents import AgentRegistry
from context import ContextEngine
from hookserver import HookServer
from plugin_manager import PluginManager
from signals import sample_signals
from theme import ThemeTracker
from stats import SysStats as ExtendedSysStats

log = logging.getLogger("companion")

MAX_LINE = 8192
VOICE_STATES = ("wake", "listening", "thinking", "speaking", "idle")
PING_S = 15
DEAD_S = 45
TICK_S = 5
SYS_S = 5
HOLD_GRACE_S = 90   # idle longer than this ends a viewing (next episode is shorter)
WHITE_K = 2700      # sent once after a scene with another colour, so auto levels are not left red or cool

# Home panel scenes: (id, name, brightness %, colour temperature K, rgb). 2500 K is the Tapo minimum.
SCENES = (
    ("ambient", "Ambient", 30, WHITE_K, None),
    ("warm", "Warm", 70, 2500, None),
    ("red", "Red", 40, None, [255, 0, 0]),
    ("full", "Full on", 100, 4000, None),
    ("off", "All off", 0, None, None),
)


def load_env(path):
    env = {}
    try:
        with open(path) as f:
            for line in f:
                line = line.strip()
                if not line or line.startswith("#") or "=" not in line:
                    continue
                k, v = line.split("=", 1)
                env[k.strip()] = v.strip().strip('"').strip("'")
    except OSError:
        pass
    return env



SEG_TYPES = ("intro", "recap", "credits")


def clean_segments(seg):
    """Skip segments from the cinema player: at most 4 {type, start, end} with sane numbers."""
    out = []
    for s in seg if isinstance(seg, list) else []:
        if not isinstance(s, dict) or s.get("type") not in SEG_TYPES:
            continue
        a, b = s.get("start"), s.get("end")
        if isinstance(a, (int, float)) and isinstance(b, (int, float)) and 0 <= a < b <= 6 * 3600:
            out.append({"type": s["type"], "start": round(float(a), 1), "end": round(float(b), 1)})
        if len(out) == 4:
            break
    return out

class Config:
    def __init__(self, env):
        g = lambda k, d="": os.environ.get(k, env.get(k, d))
        self.port = int(g("COMPANION_PORT", "8345"))
        self.bind = g("COMPANION_BIND", "0.0.0.0")
        self.board_token = g("COMPANION_BOARD_TOKEN")
        self.cinema_token = g("COMPANION_CINEMA_TOKEN")
        self.homebot_url = g("HOMEBOT_URL", "http://127.0.0.1:8321")
        self.homebot_env = os.path.expanduser(g("HOMEBOT_ENV", "~/HomeServer/Apps/homebot/.env"))
        self.ambience = g("AMBIENCE", "off").lower() in ("1", "on", "true", "yes")
        # light.entity_id:scale (scale = the light's max brightness: 100 for Tapo, 255 for WiZ)
        self.lights = []
        for item in filter(None, (s.strip() for s in g("AMBIENCE_LIGHTS").split(","))):
            ent, _, scale = item.partition(":")
            self.lights.append((ent, int(scale or 255)))
        self.levels = {  # percent; 0 = off
            "movie": int(g("AMBIENCE_MOVIE", "10")),
            "pause": int(g("AMBIENCE_PAUSE", "30")),
            "bright": int(g("AMBIENCE_BRIGHT", "80")),
            "off": 0,
        }
        self.purifier = g("AMBIENCE_PURIFIER")         # e.g. fan.air_purifier
        self.purifier_movie = g("AMBIENCE_PURIFIER_MOVIE", "silent")
        self.purifier_after = g("AMBIENCE_PURIFIER_AFTER", "auto")
        self.mdns = g("COMPANION_MDNS", "on").lower() not in ("0", "off", "false", "no")
        self.hook_port = int(g("COMPANION_HOOK_PORT", "8346"))
        self.hook_token = g("COMPANION_HOOK_TOKEN", "")
        self.stats_s = max(1, int(g("STATS_S", "2")))
        self.recap_hour = int(g("RECAP_HOUR", "19"))  # evening "today" pop-in; -1 = never
        self.day_path = None  # main() sets it: today's agent counts survive a restart
        self.home_path = None  # main() sets it: the Home panel's auto switch survives a restart


class HomeBot:
    """The few HomeBot calls the ambience needs. Runs blocking HTTP in a thread."""

    def __init__(self, cfg):
        self.cfg = cfg
        self.key = load_env(cfg.homebot_env).get("HOMEBOT_API_KEY", "")

    def _rgb_lights(self):
        req = urllib.request.Request(self.cfg.homebot_url + "/api/entities", headers={"X-API-Key": self.key})
        with urllib.request.urlopen(req, timeout=8) as r:
            lights = json.load(r)["domains"]["light"]["entities"]
        return {e["entity_id"] for e in lights if "rgb" in (e.get("attributes") or {}).get("supported_features", [])}

    async def rgb_lights(self):
        """Entity ids of the lights that can show a colour; empty when HomeBot cannot say."""
        try:
            return await asyncio.to_thread(self._rgb_lights)
        except Exception as e:  # noqa: BLE001
            log.warning("ambience: cannot list colour lights: %s", e)
            return set()

    def _post(self, path, body):
        req = urllib.request.Request(self.cfg.homebot_url + path, data=json.dumps(body).encode(),
                                     headers={"Content-Type": "application/json", "X-API-Key": self.key},
                                     method="POST")
        with urllib.request.urlopen(req, timeout=8) as r:
            return r.status

    async def post(self, path, body):
        if not self.key:
            log.warning("ambience: no HOMEBOT_API_KEY in %s", self.cfg.homebot_env)
            return None
        try:
            return await asyncio.to_thread(self._post, path, body)
        except Exception as e:  # noqa: BLE001 - log and carry on, the film matters more
            log.warning("ambience: %s failed: %s", path, e)
            return None


class Ambience:
    def __init__(self, cfg, homebot):
        self.cfg, self.hb = cfg, homebot
        self.current = None
        self.history = []  # (preset, dry_run) for tests and the status line
        self.auto = True      # follow playback
        self.tinted = False   # the lamps are not at WHITE_K: the next white level must say so
        self.lock = asyncio.Lock()
        saved = {}
        if cfg.home_path:
            try:
                with open(cfg.home_path) as f:
                    saved = json.load(f)
            except (OSError, ValueError):
                pass
        if isinstance(saved, dict):
            self.auto = saved.get("auto") is not False
            self.tinted = saved.get("tinted") is True

    @property
    def enabled(self):
        return bool(self.cfg.ambience and self.cfg.lights)

    def save(self):
        if not self.cfg.home_path:
            return
        try:
            with open(self.cfg.home_path, "w") as f:
                json.dump({"auto": self.auto, "tinted": self.tinted}, f)
        except OSError as e:
            log.warning("ambience: cannot save %s: %s", self.cfg.home_path, e)

    async def apply(self, preset):
        async with self.lock:
            return await self._apply(preset)

    async def _apply(self, preset):
        scene = next((x for x in SCENES if x[0] == preset), None)
        if (preset not in self.cfg.levels and not scene) or preset == self.current:
            return False
        kelvin = rgb = None
        if preset in self.cfg.levels:
            pct = self.cfg.levels[preset]
            if self.tinted:
                kelvin = WHITE_K
        else:
            _, _, pct, kelvin, rgb = scene
        self.current = preset
        dry = not self.enabled
        self.history.append((preset, dry))
        if dry:
            log.info("ambience %s: would set lights to %d%% (dry run; AMBIENCE=on and AMBIENCE_LIGHTS to enable)",
                     preset, pct)
            return True
        colour = await self.hb.rgb_lights() if rgb else set()
        if rgb and not any(ent in colour for ent, _ in self.cfg.lights):
            log.warning("ambience %s: no colour light, leaving the lights alone", preset)
            self.current = None
            return False
        for ent, scale in self.cfg.lights:
            if pct <= 0 or (rgb and ent not in colour):
                body = {"state": "off"}
            else:
                body = {"state": "on", "brightness": max(1, round(scale * pct / 100))}
                if rgb:
                    body["rgb_color"] = rgb
                elif kelvin:
                    body["color_temp_kelvin"] = kelvin
            await self.hb.post(f"/api/entities/{ent}/light", body)
        # only what was really sent counts: "off" leaves a lamp's colour as it was
        tinted = bool(rgb) or kelvin != WHITE_K if pct > 0 and (rgb or kelvin) else self.tinted
        if tinted != self.tinted:
            self.tinted = tinted
            self.save()
        if self.cfg.purifier and preset in self.cfg.levels:
            mode = self.cfg.purifier_movie if preset == "movie" else self.cfg.purifier_after
            await self.hb.post(f"/api/entities/{self.cfg.purifier}/climate", {"mode": mode})
        log.info("ambience %s: lights %d%%", preset, pct)
        return True


class SysStats:
    """Mac health for the board's rings, stdlib only (psutil isn't in the launchd Python).

    cpu   % of all cores, from `ps` (a short decaying average per process)
    ram   % in use, from kern.memorystatus_level (% available, what Activity Monitor's pressure uses)
    disk  % used of the Data volume (/ is the sealed system snapshot and always looks empty)
    therm macOS thermal state 0 nominal, 1 fair, 2 serious, 3 critical (NSProcessInfo; no root needed).
          Apple Silicon has no root-free temperature in degrees, so this is the "temp" ring.
    """

    DISK_PATH = "/System/Volumes/Data"

    def __init__(self):
        self.ncpu = os.cpu_count() or 1
        self._therm = self._thermal_reader()

    @staticmethod
    def _thermal_reader():
        try:
            objc = ctypes.cdll.LoadLibrary(ctypes.util.find_library("objc"))
            ctypes.cdll.LoadLibrary("/System/Library/Frameworks/Foundation.framework/Foundation")
            objc.objc_getClass.restype = ctypes.c_void_p
            objc.sel_registerName.restype = ctypes.c_void_p
            send = ctypes.CFUNCTYPE(ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p)(("objc_msgSend", objc))
            send_long = ctypes.CFUNCTYPE(ctypes.c_long, ctypes.c_void_p, ctypes.c_void_p)(("objc_msgSend", objc))
            info = send(objc.objc_getClass(b"NSProcessInfo"), objc.sel_registerName(b"processInfo"))
            sel = objc.sel_registerName(b"thermalState")
            return lambda: int(send_long(info, sel))
        except Exception:  # noqa: BLE001 - not macOS, or no Foundation
            return None

    @staticmethod
    def _run(*cmd):
        return subprocess.run(cmd, capture_output=True, text=True, timeout=5).stdout

    def sample(self):
        out = {"t": "sys"}
        try:
            total = sum(float(x) for x in self._run("ps", "-A", "-o", "%cpu=").split())
            out["cpu"] = int(min(100, round(total / self.ncpu)))
        except (OSError, ValueError, subprocess.SubprocessError):
            pass
        try:
            out["ram"] = int(max(0, min(100, 100 - int(self._run("sysctl", "-n", "kern.memorystatus_level")))))
        except (OSError, ValueError, subprocess.SubprocessError):
            pass
        try:
            path = self.DISK_PATH if os.path.isdir(self.DISK_PATH) else "/"
            du = shutil.disk_usage(path)
            out["disk"] = int(round((du.total - du.free) * 100 / du.total))
        except OSError:
            pass
        if self._therm:
            try:
                out["therm"] = self._therm()
            except Exception:  # noqa: BLE001
                pass
        return out


class Client:
    def __init__(self, reader, writer, role, info):
        self.reader, self.writer, self.role, self.info = reader, writer, role, info
        self.last_seen = time.monotonic()
        self.peer = writer.get_extra_info("peername")

    async def send(self, msg):
        try:
            self.writer.write((json.dumps(msg, separators=(",", ":")) + "\n").encode())
            await self.writer.drain()
            return True
        except (ConnectionError, RuntimeError, OSError):
            return False

    def close(self):
        try:
            self.writer.close()
        except Exception:  # noqa: BLE001
            pass


class Hub:
    def __init__(self, cfg):
        self.cfg = cfg
        self.boards = set()
        self.cinemas = set()
        self.np = {"t": "np", "state": "idle"}
        self.np_at = time.monotonic()
        self.ambience = Ambience(cfg, HomeBot(cfg))
        self.hold = None     # scene picked on the Home panel, until the viewing ends
        self.idle_at = time.monotonic()  # when playback last stopped; None while something plays
        self.server = None
        self.mdns_proc = None
        self.stats = ExtendedSysStats()
        self.sys = None  # last SysStats sample
        self.agents = AgentRegistry(day_path=cfg.day_path)
        self.last_agent_scan = 0.0
        self.ctx_engine = ContextEngine()
        self.last_ctx = None
        self.last_signals = {"front_app": "", "idle_s": 0, "spotify": None}
        self.theme = ThemeTracker()
        self.plugins = PluginManager()
        self.last_tiles_at = 0.0
        self.hook_server = None

    # ---- now playing ----

    def position(self):
        """Position now, moved on since the last report while playing."""
        pos = self.np.get("pos") or 0
        if self.np.get("state") == "playing":
            pos += time.monotonic() - self.np_at
        dur = self.np.get("dur") or 0
        return min(pos, dur) if dur else pos

    async def set_np(self, msg):
        prev = self.np
        np = {"t": "np", "state": msg.get("state") if msg.get("state") in ("playing", "paused", "idle") else "idle"}
        if np["state"] != "idle":
            for k, limit in (("title", 80), ("sub", 80), ("kind", 10), ("poster", 400), ("target", 40)):
                v = msg.get(k)
                if isinstance(v, str) and v:
                    np[k] = v[:limit]
            for k in ("dur", "pos", "vol"):
                v = msg.get(k)
                if isinstance(v, (int, float)) and v >= 0:
                    np[k] = round(float(v), 1)
            seg = clean_segments(msg.get("seg"))
            if seg:
                np["seg"] = seg
        self.np, self.np_at = np, time.monotonic()
        changed = any(prev.get(k) != np.get(k) for k in ("state", "title", "sub", "dur", "vol", "seg"))
        jumped = abs((prev.get("pos") or 0) - (np.get("pos") or 0)) > 15
        if changed or jumped:
            await self.broadcast_boards(np)
        else:
            await self.broadcast_boards({"t": "tick", "pos": np.get("pos", 0), "state": np["state"]})
        if prev.get("state") != np["state"]:
            log.info("now playing: %s %s", np["state"], np.get("title", ""))
            await self.on_state_change(prev.get("state"), np)

    async def on_state_change(self, old, np):
        new = np["state"]
        if new == "idle":
            self.idle_at = time.monotonic()
        else:
            if self.hold and self.idle_at is not None and time.monotonic() - self.idle_at > HOLD_GRACE_S:
                self.hold = None
                self.ambience.current = None
                await self.send_home()
            self.idle_at = None
        if not self.ambience.auto or self.hold:
            return
        if new == "playing":
            await self.ambience.apply("movie")
        elif new == "paused":
            await self.ambience.apply("pause")
        elif new == "idle" and old in ("playing", "paused"):
            await self.ambience.apply("bright")

    # ---- the cinema player's Home panel ----

    def home_state(self):
        return {"t": "home", "available": self.ambience.enabled, "auto": self.ambience.auto, "hold": self.hold,
                "scenes": [{"id": x[0], "name": x[1]} for x in SCENES]}

    async def send_home(self):
        for c in list(self.cinemas):
            if not await c.send(self.home_state()):
                self.drop(c)

    async def home_cmd(self, msg):
        auto, scene = msg.get("auto"), msg.get("scene")
        if isinstance(auto, bool):
            self.ambience.auto, self.hold, self.ambience.current = auto, None, None
            self.ambience.save()
            await self.send_home()
            state = self.np.get("state")
            if auto and state in ("playing", "paused"):
                await self.ambience.apply("movie" if state == "playing" else "pause")
        elif any(x[0] == scene for x in SCENES):
            self.hold = scene if self.ambience.auto else None
            self.ambience.current = None  # a manual pick always applies
            if self.np.get("state") == "idle":
                self.idle_at = time.monotonic()
            await self.send_home()
            if not await self.ambience.apply(scene):
                self.hold = None
                await self.send_home()

    # ---- routing ----

    async def broadcast_boards(self, msg):
        for c in list(self.boards):
            if not await c.send(msg):
                self.drop(c)

    async def to_cinema(self, action, payload=None):
        msg = {"t": "cmd", "action": action, "payload": payload or {}}
        if not self.cinemas:
            log.info("cmd %s: no cinema player connected", action)
            return False
        for c in list(self.cinemas):
            if not await c.send(msg):
                self.drop(c)
        return True

    async def board_cmd(self, msg):
        a, v = msg.get("a"), msg.get("v")
        state = self.np.get("state")
        if a == "toggle":
            a = "pause" if state == "playing" else "play"
        if a == "pause":
            ok = await self.to_cinema("pause")
            if ok:  # optimistic: the player confirms with its next report
                await self.set_np({**self.np, "pos": self.position(), "state": "paused"})
        elif a == "play":
            ok = await self.to_cinema("resume")
            if ok:
                await self.set_np({**self.np, "pos": self.position(), "state": "playing"})
        elif a in ("seek", "seek_rel") and isinstance(v, (int, float)):
            pos = v if a == "seek" else self.position() + v
            dur = self.np.get("dur") or 0
            pos = max(0.0, min(pos, dur - 1 if dur else pos))
            if await self.to_cinema("seek", {"timeMs": int(pos * 1000)}):
                await self.set_np({**self.np, "pos": pos})
        elif a == "vol" and isinstance(v, (int, float)):
            vol = int(max(0, min(100, v)))
            if await self.to_cinema("setVolume", {"volume": vol}):
                await self.set_np({**self.np, "pos": self.position(), "vol": vol})
        elif a == "next":
            await self.to_cinema("next")
        elif a == "subs":  # toggle subtitles: the player's own "C" shortcut, nothing else
            await self.to_cinema("key", {"key": "c"})
        else:
            log.info("board: unknown cmd %r", msg)

    def drop(self, c):
        self.boards.discard(c)
        self.cinemas.discard(c)
        c.close()

    async def handle(self, reader, writer):
        peer = writer.get_extra_info("peername")
        try:
            line = await asyncio.wait_for(reader.readline(), 10)
            hello = json.loads(line) if line else {}
        except (asyncio.TimeoutError, ValueError, OSError):
            writer.close()
            return
        role = hello.get("role")
        want = {"board": self.cfg.board_token, "cinema": self.cfg.cinema_token}.get(role)
        if hello.get("t") != "hello" or not want or not secrets.compare_digest(str(hello.get("token", "")), want):
            log.warning("rejected client %s (role %r)", peer, role)
            writer.close()
            return
        c = Client(reader, writer, role, hello)
        (self.boards if role == "board" else self.cinemas).add(c)
        log.info("%s connected from %s %s", role, peer[0] if peer else "?", hello.get("fw", ""))
        if role == "cinema":
            await c.send(self.home_state())
        if role == "board":
            await c.send({**self.np, "pos": round(self.position(), 1)})
            if self.sys:
                await c.send(self.sys)
            await c.send(self.agents.to_message())
            await c.send(self.theme.current)
            for tile in await asyncio.to_thread(self.plugins.build_tiles, self.plugin_ctx()):
                await c.send(tile)
        try:
            while True:
                line = await reader.readline()
                if not line:
                    break
                if len(line) > MAX_LINE:
                    log.warning("%s sent an oversized line, dropping it", role)
                    break
                c.last_seen = time.monotonic()
                try:
                    msg = json.loads(line)
                except ValueError:
                    continue
                if not isinstance(msg, dict):
                    continue
                await self.dispatch(c, msg)
        except (OSError, asyncio.IncompleteReadError, ValueError):  # includes resets and TCP timeouts
            pass
        finally:
            self.drop(c)
            log.info("%s disconnected", role)
            if role == "cinema" and not self.cinemas and self.np.get("state") != "idle":
                await self.set_np({"state": "idle"})

    async def dispatch(self, c, msg):
        t = msg.get("t")
        if t == "pong":
            return
        if c.role == "cinema" and t == "np":
            await self.set_np(msg)
        elif c.role == "cinema" and t == "home":
            await self.home_cmd(msg)
        elif c.role == "board" and t == "cmd":
            await self.board_cmd(msg)
        elif c.role == "board" and t == "amb":
            p = msg.get("preset")
            if isinstance(p, str):
                self.ambience.current = None  # a manual pick always applies
                await self.ambience.apply(p)
        elif c.role == "board" and t == "event":
            log.info("board event: %s", msg.get("e"))
        elif c.role == "board" and t == "focus_session":
            sid = msg.get("id")
            if isinstance(sid, str) and sid:
                await asyncio.to_thread(self.agents.focus_session, sid)
        elif c.role == "board" and t == "lock":
            face = msg.get("face")
            self.ctx_engine.set_lock(face if isinstance(face, str) else None)
            await self.refresh_context()
        elif c.role == "board" and t == "seen":
            log.info("board dismissed pop-in: %s", msg.get("kind"))
        elif c.role == "board" and t == "tile_action":
            tid = str(msg.get("tile") or "")
            aid = str(msg.get("a") or "")
            ok, text = await asyncio.to_thread(self.plugins.handle_action, tid, aid, self.plugin_ctx())
            await c.send({
                "t": "event",
                "kind": "macro",
                "text": text[:48],
                "mood": "happy" if ok else "worried",
                "target": "orbit",
            })
            await self.broadcast_tiles()
        elif t == "ping":
            await c.send({"t": "pong"})

    # ---- housekeeping ----

    async def heartbeat(self):
        while True:
            await asyncio.sleep(TICK_S)
            now = time.monotonic()
            for c in list(self.boards | self.cinemas):
                if now - c.last_seen > DEAD_S:
                    log.info("%s timed out", c.role)
                    self.drop(c)
            if self.np.get("state") == "playing":
                await self.broadcast_boards({"t": "tick", "pos": round(self.position(), 1), "state": "playing"})
            if int(now) % PING_S < TICK_S:
                for c in list(self.boards | self.cinemas):
                    await c.send({"t": "ping"})

    async def refresh_context(self):
        inputs = {
            "np": self.np,
            "agent_waiting": bool(self.agents.waiting_sessions()),
            "agent_active": self.agents.has_active(),
            "front_app": self.last_signals.get("front_app", ""),
            "idle_s": self.last_signals.get("idle_s", 0),
            "spotify": self.last_signals.get("spotify"),
        }
        ctx = self.ctx_engine.decide(inputs)
        if ctx != self.last_ctx:
            self.last_ctx = ctx
            await self.broadcast_boards(ctx)

    async def on_claude_hook(self, payload):
        ev = self.agents.on_hook(payload)
        await self.broadcast_boards(self.agents.to_message())
        await self.refresh_context()
        if ev:
            await self.broadcast_boards(ev)

    async def on_limits(self, payload):
        if self.agents.set_limits(payload):
            await self.broadcast_boards(self.agents.to_message())

    async def on_voice(self, payload):
        """What a voice assistant on this Mac is doing, for the board to show. Unknown states are dropped."""
        if payload.get("state") in VOICE_STATES:
            await self.broadcast_boards({"t": "voice", "state": payload["state"]})

    async def on_build_hook(self, payload):
        ev = self.ctx_engine.on_build(payload)
        await self.refresh_context()
        if ev:
            await self.broadcast_boards(ev)

    def plugin_ctx(self):
        return {
            "sys": self.sys,
            "signals": self.last_signals,
            "agents": self.agents.to_message(),
            "np": self.np,
        }

    async def broadcast_tiles(self):
        tiles = await asyncio.to_thread(self.plugins.build_tiles, self.plugin_ctx())
        await self.broadcast_boards({"t": "tiles_meta", "count": len(tiles)})
        for tile in tiles:
            await self.broadcast_boards(tile)

    def debug_state(self):
        return {
            "signals": self.last_signals,
            "context": self.last_ctx,
            "agents": self.agents.to_message(),
            "sys": self.sys,
            "tiles": self.plugins.build_tiles(self.plugin_ctx()),
        }

    def tile_api_handlers(self):
        async def _toggle(p):
            ok = self.plugins.set_enabled(str(p.get("id") or ""), bool(p.get("enabled")))
            if ok:
                await self.broadcast_tiles()
            return {"ok": ok, "catalog": self.plugins.list_catalog()}

        async def _move(p):
            ok = self.plugins.move_tile(str(p.get("id") or ""), int(p.get("delta") or 0))
            if ok:
                await self.broadcast_tiles()
            return {"ok": ok, "catalog": self.plugins.list_catalog()}

        async def _settings(p):
            ok = self.plugins.update_settings(str(p.get("id") or ""), p.get("patch") or {})
            if ok:
                await self.broadcast_tiles()
            return {"ok": ok, "catalog": self.plugins.list_catalog()}

        return {
            "list": lambda: {"catalog": self.plugins.list_catalog()},
            "toggle": _toggle,
            "move": _move,
            "settings": _settings,
        }

    async def sys_loop(self):
        """Mac health + context signals + tiles, sampled only while a board is connected."""
        while True:
            if self.boards:
                self.sys = await asyncio.to_thread(self.stats.sample)
                await self.broadcast_boards(self.sys)
                ev = self.ctx_engine.check_sys_events(self.sys)
                if ev:
                    await self.broadcast_boards(ev)
                self.last_signals = await asyncio.to_thread(sample_signals)
                await self.refresh_context()
                theme = await asyncio.to_thread(self.theme.update, self.last_signals.get("spotify"))
                if theme:
                    await self.broadcast_boards(theme)
                now = time.monotonic()
                if now - self.last_agent_scan >= 60.0:
                    self.last_agent_scan = now
                    await asyncio.to_thread(self.agents.scan_limit_hits)
                    await asyncio.to_thread(self.agents.day.count_commits)
                if self.np.get("state") != "playing":  # not over a film: it waits until the film is done
                    recap = self.agents.day.recap_event(self.cfg.recap_hour)
                    if recap:
                        await self.broadcast_boards(recap)
                if now - self.last_tiles_at >= 8.0:
                    self.last_tiles_at = now
                    await self.broadcast_boards(self.agents.to_message())
                    await self.broadcast_tiles()
            await asyncio.sleep(self.cfg.stats_s)

    def start_mdns(self):
        if not self.cfg.mdns or not shutil.which("dns-sd"):
            return
        self.mdns_proc = asyncio.ensure_future(asyncio.create_subprocess_exec(
            "dns-sd", "-R", "HomeBot Companion", "_homebot-companion._tcp", "local", str(self.cfg.port),
            stdout=asyncio.subprocess.DEVNULL, stderr=asyncio.subprocess.DEVNULL))

    async def run(self):
        if not self.cfg.board_token or not self.cfg.cinema_token:
            log.error("COMPANION_BOARD_TOKEN and COMPANION_CINEMA_TOKEN must be set (make install creates them)")
            sys.exit(2)
        self.server = await asyncio.start_server(self.handle, self.cfg.bind, self.cfg.port, limit=MAX_LINE * 2)
        self.hook_server = HookServer(
            self.cfg.hook_port, self.cfg.hook_token, self.on_claude_hook, self.on_build_hook,
            self.debug_state, self.tile_api_handlers(), self.on_limits, self.on_voice
        )
        await self.hook_server.start()
        log.info("listening on %s:%d, ambience %s", self.cfg.bind, self.cfg.port,
                 "ON" if self.cfg.ambience and self.cfg.lights else "dry run")
        self.start_mdns()
        hb = asyncio.create_task(self.heartbeat())
        st = asyncio.create_task(self.sys_loop())
        try:
            async with self.server:
                await self.server.serve_forever()
        finally:
            hb.cancel()
            st.cancel()
            if self.hook_server:
                await self.hook_server.stop()
            if self.mdns_proc and self.mdns_proc.done():
                try:
                    self.mdns_proc.result().terminate()
                except ProcessLookupError:
                    pass


def main():
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(message)s")
    here = os.path.dirname(os.path.abspath(__file__))
    cfg = Config(load_env(os.environ.get("COMPANION_ENV", os.path.join(here, ".env"))))
    cfg.day_path = os.path.join(here, "agents_today.json")
    cfg.home_path = os.path.join(here, "home.json")
    hub = Hub(cfg)
    loop = asyncio.new_event_loop()
    for s in (signal.SIGTERM, signal.SIGINT):
        loop.add_signal_handler(s, loop.stop)
    try:
        loop.run_until_complete(hub.run())
    except RuntimeError:
        pass


if __name__ == "__main__":
    main()
