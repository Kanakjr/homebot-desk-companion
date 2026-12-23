#!/usr/bin/env python3
"""Live emulator for the HomeBot Bot round UI, in a browser.

Builds and runs tools/sim/sim_live (the real LVGL UI + the real companion protocol parser in real
time) and serves it on http://127.0.0.1:8470: click / drag on the round screen to touch it, inject
hub messages, overlay tap targets and tap maps, take screenshots. Scripts (tools/sim/ux_run.py)
drive the same HTTP API.

    python3 tools/sim/live.py [--port 8470] [--scenario home] [--fixtures]
                              [--hub 127.0.0.1:8345 [--hub-token-env VAR] [--allow-actions]]

--hub connects to a HomeBot Companion as an extra "board" (the companion keeps a set of boards, so
the real device stays connected) and feeds every hub line through the firmware parser. Board->hub
messages are logged; only harmless ones (cmd, seen, lock) are forwarded unless --allow-actions,
because tile_action runs Mac macros and focus_session raises windows. HomeBot REST calls (lights,
scenes) are never sent anywhere: the sim logs them as FX lines.

Stdlib only. API:
  GET  /                  the emulator page
  GET  /frame?since=N     raw RGB888 466x466 (X-Frame header); 204 if unchanged
  POST /cmd               one sim command (see sim_live.cpp); state/targets/tapmap return JSON
  POST /inject            one companion JSON line
  POST /fixture?name=X    a canned set of hub messages (GET /fixtures lists them)
  GET  /log?since=N       log lines (FX, BRIGHT, firmware log, hub traffic)
  GET  /shot.png          the current frame as a round PNG; POST /shot?name=X also saves it to --out
"""
import argparse
import json
import mmap
import os
import queue
import re
import socket
import struct
import subprocess
import sys
import threading
import time
import zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

HERE = os.path.dirname(os.path.abspath(__file__))
BOT = os.path.abspath(os.path.join(HERE, "..", ".."))
W = H = 466
SCREENS = ["HOME(v1)", "ROOM", "MUSIC", "MAC", "ACTIONS", "CREW", "PET", "TILES"]

# ---- canned hub messages (exactly what homebot-companion sends) ----
FIXTURES = {
    "sys_ok": [{"t": "sys", "cpu": 23, "ram": 61, "disk": 49, "therm": 0, "bright": 40}],
    "sys_hot": [{"t": "sys", "cpu": 97, "ram": 88, "disk": 49, "therm": 2, "bright": 40}] * 3,
    "agents": [{"t": "agents", "limits": {"five_hour": {"pct": 42, "reset_min": 95}, "seven_day": {"pct": 18, "reset_min": 5000}},
                "today": {"runs": 6, "mins": 134, "edits": 23, "commits": 9, "hours": "000000000124310242100000"},
                "sessions": [
                    {"id": "s1", "repo": "homebot-bot", "provider": "claude", "task": "UI fixes", "step": "Needs input", "state": "waiting", "run_s": 340},
                    {"id": "g1", "repo": "esp-ui-v2", "provider": "gemini", "task": "build", "step": "Flashing build", "state": "working"},
                    {"id": "s2", "repo": "homeserver", "provider": "claude", "task": "tests", "step": "Finished", "state": "done", "run_s": 252, "ago_s": 180, "edits": 3, "bg": 1,
                     "result": "Fixed the login bug and added a test for it. All 42 tests pass."}]}],
    # no plan limits known, a result as long as the hub ever sends, a long repo name
    "agents_long": [{"t": "agents", "today": {"runs": 23, "mins": 1130, "edits": 188, "commits": 41, "hours": "100000012344444443210012"},
                     "sessions": [{"id": "l1", "repo": "homebot-desk-companion-x", "provider": "claude", "task": "x", "step": "Finished", "state": "done",
                                   "run_s": 5025, "ago_s": 3000, "edits": 41, "bg": 2,
                                   "result": "Moved the whole checkout flow to the new payments service, rewrote the retry logic, and updated every integration test. Two of them still fail on W"}]}],
    "limit_hit": [{"t": "agents", "limits": {"five_hour": {"pct": 100, "reset_min": 84}}, "today": {"runs": 9, "mins": 200, "edits": 3, "hours": "0" * 24}, "sessions": []}],
    "agents_old_hub": [{"t": "agents", "usage": {"pct": 42}, "sessions": [{"id": "o1", "repo": "old", "step": "Edit a.py", "state": "working"}]}],
    "popin_done": [{"t": "event", "kind": "agent_done", "text": "homeserver finished \u00b7 4m", "mood": "happy", "target": "crew", "id": "s2"}],
    "popin_recap": [{"t": "event", "kind": "recap", "text": "Today: 6 runs, 2h 14m", "mood": "happy", "target": "recap"}],
    "agents_none": [{"t": "agents", "sessions": []}],
    "popin_waiting": [{"t": "event", "kind": "agent_waiting", "text": "homebot-bot wants to run Bash",
                       "mood": "surprised", "target": "crew", "id": "s1"}],
    "popin_build_fail": [{"t": "event", "kind": "build_fail", "text": "esp-ui-v2 build failed", "mood": "worried", "target": "crew"}],
    "tiles": [
        {"t": "tiles_meta", "count": 4},
        {"t": "tile", "id": "room", "idx": 0, "of": 4, "tpl": "quad_arcs", "accent": "#f59e0b", "title": "ROOM",
         "labels": ["WORK", "MOVIE", "SLEEP", "AIR"], "colors": ["#f59e0b", "#f2994a", "#818cf8", "#5fd4e6"], "active": 0},
        {"t": "tile", "id": "pulse", "idx": 1, "of": 4, "tpl": "sparkline_kv", "accent": "#34d399", "pct": 38,
         "title": "PULSE \u00b7 MAC MINI", "spark": "2233454323456432",
         "rows": [["Top CPU", "clang 38%", "#34d399"], ["Top RAM", "node 4.2G", "#60a5fa"], ["Net I/O", "12.4 MB/s", "#f59e0b"]]},
        {"t": "tile", "id": "git", "idx": 2, "of": 4, "tpl": "matrix_grid", "accent": "#39d353", "pct": 76,
         "title": "GIT STREAK", "metric": "18 DAYS", "sub": "412 commits this yr",
         "grid": "01231024312342101234342120341243210234421342310234"},
        {"t": "tile", "id": "macros", "idx": 3, "of": 4, "tpl": "button_ring", "accent": "#5fd4e6", "title": "MAC MACROS",
         "buttons": [["LOCK", "lock", "#f472b6"], ["MUTE", "mute", "#ffd166"], ["DND", "dnd", "#60a5fa"],
                     ["SHOT", "shot", "#34d399"], ["SLEEP", "sleep", "#818cf8"]]}],
    "movie_play": [{"t": "np", "state": "playing", "title": "The Long Night Shift", "sub": "2026", "kind": "movie",
                    "dur": 7680, "pos": 2950, "vol": 80}],
    "movie_pause": [{"t": "np", "state": "paused", "title": "The Long Night Shift", "sub": "2026", "kind": "movie",
                     "dur": 7680, "pos": 2950, "vol": 80}],
    "movie_stop": [{"t": "np", "state": "idle"}],
    # an episode 70 s in, inside the intro marker (60..92 s): the Cinema app shows SKIP INTRO
    "movie_play_intro": [{"t": "np", "state": "playing", "title": "Harbour Lights", "sub": "S2 E3", "kind": "episode",
                          "dur": 2700, "pos": 70, "vol": 80,
                          "seg": [{"type": "intro", "start": 60, "end": 92}, {"type": "credits", "start": 2610, "end": 2700}]}],
    "theme_warm": [{"t": "theme", "accent": "#ff5a4d", "accent2": "#ff9a52", "src": "spotify"}],
    "theme_reset": [{"t": "theme", "accent": None}],
    "context_music": [{"t": "context", "face": "music", "app": "SPOTIFY", "line": "Blinding Lights", "progress": 0.4, "accent": "#5fd4e6"}],
}
FIXTURES["demo"] = FIXTURES["sys_ok"] + FIXTURES["agents"] + FIXTURES["tiles"]
SAFE_HUB = {"cmd", "seen", "lock", "pong"}


def png_bytes(rgb, w=W, h=H, round_mask=True, bg=(16, 16, 18)):
    rows = bytearray()
    r2 = (w / 2) ** 2
    for y in range(h):
        rows.append(0)
        line = bytearray(rgb[y * w * 3:(y + 1) * w * 3])
        if round_mask:
            dy = y - h / 2 + 0.5
            for x in range(w):
                dx = x - w / 2 + 0.5
                if dx * dx + dy * dy > r2:
                    line[x * 3:x * 3 + 3] = bytes(bg)
        rows += line
    chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes(rows), 6)) + chunk(b"IEND", b""))


class Sim:
    """The sim_live process: commands in on stdin, tagged lines out on stdout, frames via mmap."""

    def __init__(self, binary, fb_path, scenario):
        self.proc = subprocess.Popen([binary, fb_path, scenario], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                     stderr=subprocess.STDOUT, text=True, bufsize=1, cwd=os.path.dirname(fb_path))
        self.log, self.log_lock = [], threading.Lock()
        self.replies = {t: queue.Queue() for t in ("STATE", "TARGETS", "TAPMAP")}
        self.q_lock, self.w_lock = threading.Lock(), threading.Lock()
        self.on_fx = None
        early = []
        while True:  # boot log lines (brightness, cat decoder) can come before READY
            line = self.proc.stdout.readline()
            if not line:
                raise RuntimeError("sim did not start:\n" + "".join(early[-40:]))
            if line.startswith("READY"):
                break
            early.append(line)
        for line in early:
            self.add_log(line.rstrip("\n"))
        f = open(fb_path, "r+b")
        self.fb = mmap.mmap(f.fileno(), 16 + W * H * 3)
        threading.Thread(target=self._reader, daemon=True).start()

    def _reader(self):
        for line in self.proc.stdout:
            line = line.rstrip("\n")
            tag = line.split(" ", 1)[0]
            if tag in self.replies:
                self.replies[tag].put(line[len(tag) + 1:])
                continue
            self.add_log(line)
            if tag == "FX" and self.on_fx:
                try:
                    self.on_fx(json.loads(line[3:]))
                except ValueError:
                    pass
        self.add_log("SIM EXITED")

    def add_log(self, line):
        with self.log_lock:
            self.log.append({"t": round(time.time(), 3), "line": line})
            if len(self.log) > 5000:
                del self.log[:1000]

    def send(self, cmd):
        with self.w_lock:
            self.proc.stdin.write(cmd.replace("\n", " ") + "\n")
            self.proc.stdin.flush()

    def query(self, cmd, timeout=60):
        tag = cmd.split(" ", 1)[0].upper()
        with self.q_lock:
            q = self.replies[tag]
            while not q.empty():
                q.get_nowait()
            self.send(cmd)
            if tag != "TAPMAP":
                return json.loads(q.get(timeout=timeout))
            out, head = [], None
            while True:
                d = json.loads(q.get(timeout=timeout))
                if d.get("begin"):
                    head = d
                elif d.get("end"):
                    return {**head, "points": out}
                else:
                    out.append(d)

    def frame(self):
        n = struct.unpack_from("<I", self.fb, 4)[0]
        return n, self.fb[16:16 + W * H * 3]


class HubLink(threading.Thread):
    """Extra 'board' connection to a HomeBot Companion; hub lines go through the firmware parser."""

    def __init__(self, sim, host, port, token, allow_actions):
        super().__init__(daemon=True)
        self.sim, self.host, self.port, self.token, self.allow = sim, host, port, token, allow_actions
        self.sock, self.lock = None, threading.Lock()
        self.connected = False

    def run(self):
        backoff = 2
        while True:
            try:
                s = socket.create_connection((self.host, self.port), timeout=5)
                s.settimeout(None)
                hello = {"t": "hello", "role": "board", "token": self.token, "fw": "homebot-sim live", "w": W, "h": H}
                s.sendall((json.dumps(hello) + "\n").encode())
                self.sock, self.connected, backoff = s, True, 2
                self.sim.add_log(f"HUB connected to {self.host}:{self.port}")
                for raw in s.makefile("r", encoding="utf-8", errors="replace"):
                    line = raw.strip()
                    if not line:
                        continue
                    if line.startswith('{"t":"ping"') or line.startswith('{"t": "ping"'):
                        self.send({"t": "pong"})
                        continue
                    self.sim.add_log("HUB> " + line[:300])
                    self.sim.send("inject " + line)
            except OSError as e:
                self.sim.add_log(f"HUB {self.host}:{self.port} unavailable ({e}), retry in {backoff}s")
            self.connected, self.sock = False, None
            time.sleep(backoff)
            backoff = min(backoff * 2, 30)

    def send(self, msg):
        with self.lock:
            if self.sock:
                try:
                    self.sock.sendall((json.dumps(msg) + "\n").encode())
                except OSError:
                    pass

    def on_fx(self, fx):
        if fx.get("to") != "hub":
            return
        msg = {k: v for k, v in fx.items() if k != "to"}
        if msg.get("t") in SAFE_HUB or self.allow:
            self.sim.add_log("HUB< " + json.dumps(msg))
            self.send(msg)
        else:
            self.sim.add_log("HUB< (held, needs --allow-actions) " + json.dumps(msg))


def secrets_token():
    try:
        m = re.search(r'#define\s+COMPANION_TOKEN\s+"([^"]*)"', open(os.path.join(BOT, "secrets.h")).read())
        return m.group(1) if m else ""
    except OSError:
        return ""


def make_handler(sim, out_dir, hub):
    page = open(os.path.join(HERE, "live.html"), "rb").read

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *a):
            pass

        def reply(self, code, body=b"", ctype="application/json", headers=None):
            if isinstance(body, (dict, list)):
                body = json.dumps(body).encode()
            elif isinstance(body, str):
                body = body.encode()
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Cache-Control", "no-store")
            for k, v in (headers or {}).items():
                self.send_header(k, v)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def body(self):
            n = int(self.headers.get("Content-Length") or 0)
            return self.rfile.read(n).decode() if n else ""

        def do_GET(self):
            u = urlparse(self.path)
            q = parse_qs(u.query)
            if u.path == "/":
                return self.reply(200, page(), "text/html; charset=utf-8")
            if u.path == "/frame":
                n, data = sim.frame()
                if q.get("since", [""])[0] == str(n):
                    return self.reply(204)
                return self.reply(200, data, "application/octet-stream", {"X-Frame": str(n)})
            if u.path == "/log":
                since = int(q.get("since", ["0"])[0])
                with sim.log_lock:
                    total = len(sim.log)
                    lines = sim.log[since:] if since <= total else sim.log[-200:]
                return self.reply(200, {"next": total, "lines": lines[-500:]})
            if u.path == "/fixtures":
                return self.reply(200, sorted(FIXTURES))
            if u.path == "/shot.png":
                return self.reply(200, png_bytes(sim.frame()[1]), "image/png")
            if u.path == "/info":
                return self.reply(200, {"screens": SCREENS, "hub": bool(hub and hub.connected),
                                        "hub_addr": f"{hub.host}:{hub.port}" if hub else None})
            self.reply(404, {"error": "not found"})

        def do_POST(self):
            u = urlparse(self.path)
            q = parse_qs(u.query)
            try:
                if u.path == "/cmd":
                    cmd = self.body().strip()
                    head = cmd.split(" ", 1)[0]
                    if head in ("state", "targets", "tapmap"):
                        return self.reply(200, sim.query(cmd))
                    sim.send(cmd)
                    return self.reply(200, {"ok": True})
                if u.path == "/inject":
                    line = self.body().strip()
                    json.loads(line)
                    sim.add_log("INJECT " + line[:300])
                    sim.send("inject " + line)
                    return self.reply(200, {"ok": True})
                if u.path == "/fixture":
                    name = q.get("name", [""])[0]
                    for m in FIXTURES[name]:
                        sim.send("inject " + json.dumps(m))
                    sim.add_log(f"FIXTURE {name} ({len(FIXTURES[name])} msgs)")
                    return self.reply(200, {"ok": True, "count": len(FIXTURES[name])})
                if u.path == "/shot":
                    name = re.sub(r"[^\w.-]", "_", q.get("name", ["shot"])[0])
                    path = os.path.join(out_dir, name + ".png")
                    open(path, "wb").write(png_bytes(sim.frame()[1]))
                    return self.reply(200, {"path": path})
            except (KeyError, ValueError, queue.Empty) as e:
                return self.reply(400, {"error": repr(e)})
            self.reply(404, {"error": "not found"})

    return Handler


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", type=int, default=8470)
    ap.add_argument("--scenario", default="home", help="HomeBot REST mock data: home | empty | hot")
    ap.add_argument("--fixtures", action="store_true", help="inject the 'demo' hub fixtures at start")
    ap.add_argument("--hub", help="HOST:PORT of a HomeBot Companion to connect to as an extra board")
    ap.add_argument("--hub-token-env", help="env var holding the board token (default: COMPANION_TOKEN in secrets.h)")
    ap.add_argument("--allow-actions", action="store_true", help="forward tile_action / focus_session / amb to the hub")
    ap.add_argument("--out", default=os.path.join(BOT, "build", "sim-live", "shots"))
    ap.add_argument("--no-build", action="store_true")
    a = ap.parse_args()

    build = os.path.join(BOT, "build", "sim-live")
    os.makedirs(a.out, exist_ok=True)
    if not a.no_build:
        r = subprocess.run(["make", "-s", "-C", HERE, "live", f"OUT={build}"], capture_output=True, text=True)
        if r.returncode:
            sys.exit("build failed:\n" + r.stdout[-3000:] + r.stderr[-3000:])
    sim = Sim(os.path.join(build, "sim_live"), os.path.join(build, f"fb-{a.port}.raw"), a.scenario)
    hub = None
    if a.hub:
        host, _, port = a.hub.rpartition(":")
        token = os.environ.get(a.hub_token_env, "") if a.hub_token_env else secrets_token()
        hub = HubLink(sim, host or "127.0.0.1", int(port), token, a.allow_actions)
        sim.on_fx = hub.on_fx
        hub.start()
    if a.fixtures:
        for m in FIXTURES["demo"]:
            sim.send("inject " + json.dumps(m))
    srv = ThreadingHTTPServer(("127.0.0.1", a.port), make_handler(sim, a.out, hub))
    print(f"HomeBot live emulator: http://127.0.0.1:{a.port}  (shots -> {a.out})", flush=True)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        sim.proc.terminate()


if __name__ == "__main__":
    main()
