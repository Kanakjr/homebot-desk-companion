#!/usr/bin/env python3
"""UX test pass against the live emulator (tools/sim/live.py must be running).

Runs scripted user journeys through the real UI, takes a screenshot at every step, maps what a
tap does at every point of each screen, audits tap-target sizes and checks dwell / accidental-exit
behaviour. Writes <out>/results.json, <out>/*.png and <out>/report.md.

    python3 tools/sim/ux_run.py --spawn            # or: make -C tools/sim ux  (own offline emulator)
    python3 tools/sim/ux_run.py --url http://127.0.0.1:8470 [--out build/ux]

Point --url only at an emulator started WITHOUT --hub: live hub traffic overwrites the fixtures.
Exit status 1 if any critical check fails.

Checks print PASS / FAIL; FAILs are UX findings, not crashes. Needs Pillow for the overlays.
"""
import argparse
import json
import math
import os
import sys
import time
import urllib.request

from PIL import Image, ImageDraw, ImageFont

W = H = 466
PX_PER_MM = 12.84            # 466 px across a 36.3 mm active area (1.43" round AMOLED)
MIN_TARGET_MM = 7.0          # Material / HIG comfortable minimum on a watch-sized screen
FINGER_MM = 9.0
SCREENS = ["HOME(v1)", "COLOR", "MUSIC", "MAC", "RETIRED4", "CREW", "CONTROLS", "TILES"]
CTL = 6
HOME = 3
SW = {"right": (120, 233, 350, 233), "left": (350, 233, 120, 233), "up": (233, 350, 233, 120), "down": (233, 120, 233, 350)}


class Emu:
    def __init__(self, url, out):
        self.url, self.out = url.rstrip("/"), out
        self.results = {"checks": [], "steps": [], "tapmaps": {}, "targets": {}, "redraw": {}}

    def _req(self, path, body=None):
        data = body.encode() if isinstance(body, str) else body
        req = urllib.request.Request(self.url + path, data=data, method="POST" if data is not None else "GET")
        with urllib.request.urlopen(req, timeout=120) as r:
            raw = r.read()
            return raw if r.headers.get_content_type() == "image/png" else (json.loads(raw) if raw else None)

    def cmd(self, c):
        return self._req("/cmd", c)

    def state(self):
        return self.cmd("state")

    def inject(self, msg):
        self._req("/inject", json.dumps(msg))

    def log_mark(self):
        return self._req("/log?since=999999999")["next"]

    def fx_since(self, mark):
        return [l["line"][3:] for l in self._req(f"/log?since={mark}")["lines"] if l["line"].startswith("FX ")]

    def fixture(self, name):
        self._req("/fixture?name=" + name, "")

    def stale_px(self):
        """Pixels that change when the whole screen is redrawn: > 0 means a partial redraw missed
        something (what you see is not what you'd tap)."""
        a = frame_image(self)
        self.cmd("redraw")
        b = frame_image(self)
        return sum(1 for p, q in zip(a.getdata(), b.getdata()) if max(abs(x - y) for x, y in zip(p, q)) > 24)

    def shot(self, name, note=""):
        self.state()  # /cmd doesn't wait: a state query is the barrier that lets queued ff/taps finish
        png = self._req("/shot.png")
        p = os.path.join(self.out, name + ".png")
        open(p, "wb").write(png)
        st = self.state()
        self.results["steps"].append({"name": name, "note": note, "screen": SCREENS[st["screen"]], "state": st})
        return p

    def home(self):
        if self.state()["popin"]:
            self.cmd("tap 233 400")
        self.cmd("goto %d" % HOME)
        self.cmd("ff 50")

    def check(self, name, ok, detail, severity="major"):
        self.results["checks"].append({"name": name, "ok": bool(ok), "detail": detail, "severity": severity})
        print(("PASS " if ok else "FAIL ") + name + " :: " + detail)


def frame_image(emu):
    import io
    emu.state()  # barrier: see Emu.shot
    return Image.open(io.BytesIO(emu._req("/shot.png"))).convert("RGB")


def draw_tapmap(emu, screen, tile, name, hold=70):
    m = emu.cmd(f"tapmap {screen} 8 {tile} {hold}")
    base = frame_image(emu)
    none = f"screen={screen}" + (f",tile={tile}" if screen == 7 else "")
    sigs = sorted({p["sig"] for p in m["points"]} - {none})
    pal = [(255, 95, 95), (95, 212, 230), (255, 209, 102), (195, 166, 255), (126, 214, 154), (244, 114, 182),
           (124, 196, 255), (255, 155, 106), (163, 230, 53), (251, 113, 133), (56, 189, 248), (232, 121, 249)]
    ov = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    d = ImageDraw.Draw(ov)
    counts = {}
    for p in m["points"]:
        if p["sig"] == none:
            continue
        i = sigs.index(p["sig"])
        counts[p["sig"]] = counts.get(p["sig"], 0) + 1
        d.rectangle((p["x"] - 4, p["y"] - 4, p["x"] + 3, p["y"] + 3), fill=pal[i % len(pal)] + (120,))
    img = Image.alpha_composite(base.convert("RGBA"), ov).convert("RGB")
    legend_h = 18 * (len(sigs) + 1) + 10
    canvas = Image.new("RGB", (W + 360, max(H, legend_h)), (16, 16, 18))
    canvas.paste(img, (0, 0))
    cd = ImageDraw.Draw(canvas)
    try:
        font = ImageFont.truetype("/System/Library/Fonts/Menlo.ttc", 11)
    except OSError:
        font = ImageFont.load_default()
    cd.text((W + 10, 6), f"{'Hold' if hold > 300 else 'Tap'} map: {SCREENS[screen]}{' tile %d' % tile if screen == 7 else ''} (8 px grid)", fill=(230, 230, 230), font=font)
    for i, s in enumerate(sigs):
        y = 26 + i * 18
        cd.rectangle((W + 10, y, W + 20, y + 10), fill=pal[i % len(pal)])
        label = s.replace("screen=", "-> ")
        for k, nm in enumerate(SCREENS):
            label = label.replace(f"-> {k}", "-> " + nm, 1) if label.startswith(f"-> {k}") else label
        area = counts.get(s, 0) * 64 / (PX_PER_MM ** 2)
        cd.text((W + 26, y - 2), f"{area:5.0f} mm2  {label[:52]}", fill=(220, 220, 220), font=font)
    p = os.path.join(emu.out, name + ".png")
    canvas.save(p)
    total_active = sum(counts.values())
    emu.results["tapmaps"][name] = {"screen": SCREENS[screen], "tile": tile, "regions": {s: counts.get(s, 0) for s in sigs},
                                     "active_pts": total_active, "all_pts": len(m["points"])}
    return m, sigs, counts


def audit_targets(emu, name):
    t = emu.cmd("targets")
    small = []
    for o in t:
        w, h = o["x2"] - o["x1"] + 1, o["y2"] - o["y1"] + 1
        if w <= 0 or h <= 0 or (w >= W - 2 and h >= H - 2):
            continue  # full-screen canvases are covered by the tap map
        mm = (w / PX_PER_MM, h / PX_PER_MM)
        o["mm"] = [round(mm[0], 1), round(mm[1], 1)]
        if min(mm) < MIN_TARGET_MM:
            small.append(o)
    emu.results["targets"][name] = {"all": t, "small": small}
    return t, small


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--url", default="http://127.0.0.1:8470")
    ap.add_argument("--out", default=os.path.join(os.path.dirname(__file__), "..", "..", "build", "ux"))
    ap.add_argument("--spawn", action="store_true",
                    help="start a private offline emulator (no hub: deterministic), run, stop it")
    a = ap.parse_args()
    out = os.path.abspath(a.out)
    os.makedirs(out, exist_ok=True)
    proc = None
    if a.spawn:
        import subprocess
        port = 8479
        proc = subprocess.Popen([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), "live.py"),
                                 "--port", str(port)], stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
        a.url = f"http://127.0.0.1:{port}"
        for _ in range(600):  # first run builds LVGL (~1-2 min)
            try:
                urllib.request.urlopen(a.url + "/info", timeout=1)
                break
            except OSError:
                if proc.poll() is not None:
                    sys.exit("live.py exited: build failed? run it by hand to see why")
                time.sleep(0.5)
    try:
        crit = run(a.url, out)
    finally:
        if proc:
            proc.terminate()
    sys.exit(1 if crit else 0)


def run(url, out):
    e = Emu(url, out)

    # ---------- 0. baseline data: HomeBot mock + hub fixtures ----------
    e.cmd("scenario home")
    e.fixture("sys_ok")
    e.fixture("agents")
    e.fixture("tiles")
    e.fixture("movie_stop")
    e.home()
    e.cmd("ff 600")
    e.shot("00_home", "Boot / home: Mac + Stepped Chonk Cat")

    # ---------- 1. navigation map from home ----------
    nav = {}
    for d, (x0, y0, x1, y1) in SW.items():
        e.home()
        e.cmd(f"swipe {x0} {y0} {x1} {y1}")
        e.cmd("ff 400")
        st = e.state()
        nav[d] = SCREENS[st["screen"]]
        e.shot(f"01_swipe_{d}", f"finger moves {d} from home -> {nav[d]}")
    e.results["nav"] = nav
    e.check("nav: every swipe from home opens a screen", all(v != "MAC" for v in nav.values()), json.dumps(nav), "info")
    reach = set(nav.values()) | {"MAC"}
    e.check("nav: swipe down from home opens the Home controls stack", nav.get("down") == "CONTROLS", json.dumps(nav), "critical")
    bad = []
    for r in (4,):  # retired scene wheel: no way back in, not even from tools
        e.home(); e.cmd(f"goto {r}"); e.cmd("ff 100")
        if e.state()["screen"] == r:
            bad.append(SCREENS[r])
    e.check("nav: the retired scene screens can't open", not bad, f"opened: {bad}", "minor")

    # ---------- 2. dwell: does a card stay while it is useful? ----------
    def dwell(screen_name, open_dir, wait_ms, setup=None):
        e.home()
        if setup:
            setup()
        x0, y0, x1, y1 = SW[open_dir]
        e.cmd(f"swipe {x0} {y0} {x1} {y1}")
        e.cmd("ff 300")
        s0 = SCREENS[e.state()["screen"]]
        e.cmd(f"ff {wait_ms}")
        s1 = SCREENS[e.state()["screen"]]
        return s0, s1

    s0, s1 = dwell("MUSIC", "right", 30000)
    e.shot("02_music_after_30s", f"opened {s0}, Spotify playing, no touch for 30 s -> {s1}")
    e.check("dwell: Music stays while Spotify is playing (30 s)", s1 == "MUSIC",
            f"opened {s0}, after 30 s idle the board shows {s1}", "critical")
    s0, s1 = dwell("CREW", "up", 30000, lambda: e.fixture("agents"))
    e.check("dwell: Crew stays while an agent is waiting for input (30 s)", s1 == "CREW",
            f"opened {s0}, after 30 s idle -> {s1}", "major")
    e.home()
    e.cmd("swipe %d %d %d %d" % SW["left"])
    e.cmd("swipe %d %d %d %d" % SW["left"])  # tile 2 (pulse)
    e.cmd("ff 300")
    t0 = e.state()
    e.cmd("ff 30000")
    t1 = e.state()
    e.check("dwell: a tile the user paged to stays (30 s)", t1["screen"] == 7 and t1["tile"] == t0["tile"],
            f"tile {t0['tile']} on {SCREENS[t0['screen']]} -> after 30 s {SCREENS[t1['screen']]} tile {t1['tile']}", "major")
    # timing: when does a static card go home? (Home controls: nothing live on it)
    def time_to_home(open_dir, limit_ms, step=500):
        e.home()
        e.cmd("swipe %d %d %d %d" % SW[open_dir])
        e.cmd("ff 200")
        t = 0
        while t < limit_ms and e.state()["screen"] != HOME:
            e.cmd(f"ff {step}")
            t += step
        return t + 200 if t < limit_ms else None
    t = time_to_home("down", 180000)
    e.results["auto_return_static_ms"] = t
    e.check("dwell: a static card (Home controls) goes home after ~60 s, not 12 s", t is not None and 50000 <= t <= 75000,
            f"Home controls returned home after {t / 1000:.1f} s idle" if t else "never returned home within 180 s", "major")
    # a live card (Music while playing) stays long, but the burn-in cap still sends it home
    e.home()
    e.cmd("swipe %d %d %d %d" % SW["right"])
    e.cmd("ff 540000")
    s9 = SCREENS[e.state()["screen"]]
    t = 0
    while t < 120000 and e.state()["screen"] != HOME:
        e.cmd("ff 5000")
        t += 5000
    e.results["auto_return_live_ms"] = 540000 + t if t < 120000 else None
    e.check("dwell: Music while playing is still up at 9 min", s9 == "MUSIC", f"after 9 min idle: {s9}", "major")
    e.check("dwell: ...and goes home by ~10 min (AMOLED burn-in cap)", t < 120000,
            f"home after {(540000 + t) / 60000:.1f} min" if t < 120000 else "still up after 11 min", "minor")

    # ---------- 3. accidental exits / gestures inside cards ----------
    e.home()
    e.cmd("swipe %d %d %d %d" % SW["right"])  # Music
    e.cmd("ff 300")
    e.shot("03_music", "Music card")
    # the source pill: drawn whole, a 7 mm touch box, and it really switches the player
    def pill_w():
        img = frame_image(e)
        lo = hi = 233  # walk out from the middle: the ring and EQ are lit on this row too
        while lo > 0 and max(img.getpixel((lo - 1, 121))) > 10: lo -= 1
        while hi < W - 1 and max(img.getpixel((hi + 1, 121))) > 10: hi += 1
        return hi - lo + 1
    w1 = pill_w()
    e.cmd("tap 233 170"); e.cmd("ff 300")  # near the bottom of the touch box, below the pill itself
    w2 = pill_w()
    e.shot("03_music_source2", "Source pill switched to the second player")
    e.check("app Music: the source pill is drawn whole for short and long names", w1 >= 106 and w2 >= 180,
            f"{w1} px, then {w2} px wide", "major")
    mark = e.log_mark()
    e.cmd("tap 233 271"); e.cmd("ff 300"); time.sleep(0.2)
    fx = e.fx_since(mark)
    e.check("app Music: tapping the source pill switches the player", any("living_room" in f for f in fx), f"FX {fx}", "major")
    e.cmd("ff 5000")
    e.cmd("tap 233 121"); e.cmd("scenario home"); e.cmd("ff 300")  # back to Spotify, playing
    # a vertical scroll-like drag in the middle of Music
    e.cmd("swipe 233 290 233 235 200")
    e.cmd("ff 300")
    s = SCREENS[e.state()["screen"]]
    e.check("gesture: a short (55 px / 4 mm) drag on Music doesn't leave it", s == "MUSIC", f"55 px drag up in the centre -> {s}", "major")
    e.cmd("swipe 233 330 233 150 200")
    e.cmd("ff 300")
    s = SCREENS[e.state()["screen"]]
    e.check("app: a deliberate swipe on Music is the app's (volume), not an exit", s == "MUSIC", f"180 px swipe up -> {s}", "major")
    e.home()
    e.cmd("swipe %d %d %d %d" % SW["right"])
    e.cmd("ff 300")
    e.cmd("swipe 233 300 233 200 200")
    e.cmd("ff 300")
    s = SCREENS[e.state()["screen"]]
    e.check("gesture (design choice): a 100 px / 7.8 mm drag counts as a deliberate app swipe", True,
            f"100 px drag up on Music -> {s} (swipe threshold is 72 px)", "info")
    e.home()
    e.cmd("swipe %d %d %d %d" % SW["right"])
    e.cmd("ff 300")
    # a volume drag that starts a little off the ring (r=150, inside DIAL_TOUCH_R=168)
    a0, a1 = math.radians(300), math.radians(340)
    e.cmd(f"swipe {int(233 + 150 * math.sin(a0))} {int(233 - 150 * math.cos(a0))} {int(233 + 150 * math.sin(a1))} {int(233 - 150 * math.cos(a1))} 300")
    e.cmd("ff 300")
    s = SCREENS[e.state()["screen"]]
    e.check("gesture: a near-miss volume drag doesn't leave Music", s == "MUSIC", f"drag along r=150 px (just inside the ring) -> {s}", "major")

    # 12-40 px dead zone on home: neither tap nor swipe
    e.home()
    e.cmd("down 233 233")
    e.cmd("ff 60")
    e.cmd("move 258 233")
    e.cmd("ff 60")
    e.cmd("up")
    e.cmd("ff 400")
    st = e.state()
    e.results["deadzone"] = SCREENS[st["screen"]]
    e.check("gesture: a 25 px wobble on home still counts as a tap", True,
            f"25 px move on home -> {SCREENS[st['screen']]} (informational: LVGL click vs. swipe threshold)", "info")

    # ---------- 4. tiles carousel ----------
    e.home()
    e.cmd("swipe %d %d %d %d" % SW["left"])
    e.cmd("ff 300")
    for i in range(6):
        st = e.state()
        e.shot(f"04_tile_{st['tile']}", f"tile {st['tile'] + 1}/{st['tiles']}")
        e.cmd("swipe %d %d %d %d" % SW["left"])
        e.cmd("ff 300")
    st = e.state()
    e.check("tiles: swiping past the last tile stays on the store card", st["screen"] == 7, f"-> {SCREENS[st['screen']]} tile {st['tile']}", "minor")
    e.cmd("swipe %d %d %d %d" % SW["up"])
    e.cmd("ff 300")
    st = e.state()
    e.check("tiles: a vertical swipe on a tile exits to home (consistent with other cards)", st["screen"] == HOME, SCREENS[st["screen"]], "info")

    # ---------- 5. pop-ins ----------
    e.home()
    e.fixture("popin_waiting")
    e.cmd("ff 400")
    e.shot("05_popin", "agent_waiting pop-in over home")
    st = e.state()
    e.check("popin: shows on agent_waiting", st["popin"], str(st["popin"]), "major")
    e.cmd("tap 233 380")
    e.cmd("ff 400")
    st = e.state()
    e.check("popin: tapping it opens its target (Crew)", st["screen"] == 5 and not st["popin"],
            f"after tap: screen {SCREENS[st['screen']]}, popin {st['popin']}", "major")
    e.home()
    e.fixture("popin_waiting")
    e.cmd("ff 400")
    t = 0
    while t < 60000 and e.state()["popin"]:
        e.cmd("ff 500")
        t += 500
    e.results["popin_visible_ms"] = t
    e.check("popin: an agent waiting for input stays up long enough to notice (>= 30 s)", t >= 30000,
            f"pop-in hid itself after ~{t / 1000:.1f} s", "major")
    # popin over a card: does it block its controls?
    e.home()
    e.cmd("swipe %d %d %d %d" % SW["down"])  # Home controls
    e.cmd("ff 300")
    e.fixture("popin_build_fail")
    e.cmd("ff 300")
    e.shot("05_popin_over_controls", "pop-in over a Home controls card")

    # ---------- 6. movie mode round-trip ----------
    e.home()
    e.fixture("movie_play")
    e.cmd("ff 800")
    e.shot("06_movie", "movie mode")
    e.fixture("movie_stop")
    e.cmd("ff 1200")
    st = e.state()
    e.shot("06_after_movie", f"after the film ends -> {SCREENS[st['screen']]}")
    e.check("movie: after the film ends the board returns to the normal home (MAC)", st["screen"] == HOME,
            f"-> {SCREENS[st['screen']]}", "critical")
    after = st["screen"]
    if after != HOME:
        e.cmd("ff 30000")
        st2 = e.state()
        e.check("movie: the leftover screen times out to home", st2["screen"] == HOME, f"after 30 s more: {SCREENS[st2['screen']]}", "major")
        e.cmd("swipe %d %d %d %d" % SW["up"])
        e.cmd("ff 300")
        e.shot("06_after_movie_swipe_up", f"swipe up on {SCREENS[after]} -> {SCREENS[e.state()['screen']]}")
        e.results["after_movie_swipe_up"] = SCREENS[e.state()["screen"]]

    # ---------- 7. tap maps + target audits for every card ----------
    e.fixture("movie_stop")
    e.home()
    e.cmd(f"goto {CTL}"); e.cmd("ff 100")
    ncards = e.state()["cards"]
    plan = [(HOME, -1, "07_tapmap_mac"), (2, -1, "07_tapmap_music"), (5, -1, "07_tapmap_crew"),
            (CTL, 0, "07_tapmap_ctl_light"), (CTL, ncards - 2, "07_tapmap_ctl_plugs"), (CTL, ncards - 1, "07_tapmap_ctl_air"),
            (7, 0, "07_tapmap_tile_room"), (7, 3, "07_tapmap_tile_macros"), (7, 4, "07_tapmap_tile_store")]
    for scr, tile, name in plan:
        e.cmd("ff 50")
        m, sigs, counts = draw_tapmap(e, scr, tile, name)
        e.cmd(f"goto {scr}")
        if tile >= 0:
            e.cmd(f"tile {tile}")
        e.cmd("ff 300")
        t, small = audit_targets(e, name.replace("tapmap", "targets"))
        destructive = {s: n for s, n in counts.items() if "'run'" in s or "'light'" in s or "'power'" in s or "tile_action" in s
                       or "fan_mode" in s}
        cover = sum(destructive.values()) / max(1, len(m["points"]))
        if destructive:
            e.check(f"tap map {name}: a tap that changes the house needs a deliberate target",
                    cover < 0.25, f"{cover:.0%} of the screen fires a command ({len(destructive)} kinds): "
                    + "; ".join(sorted({s.split(';', 1)[1][:70] for s in destructive})), "critical" if cover > 0.5 else "major")
        for o in small:
            e.check(f"targets {name}: '{o['label'] or 'unlabelled'}' >= {MIN_TARGET_MM} mm", False,
                    f"{o['mm'][0]} x {o['mm'][1]} mm at ({o['x1']},{o['y1']})", "major")

    # ---------- 7b. hold-to-confirm on plugs / macros ----------
    def hold_test(screen, tile, x, y, hold, slide=0):
        e.home()
        e.cmd(f"goto {screen}")
        if tile >= 0:
            e.cmd(f"tile {tile}")
        e.cmd("ff 300")
        mark = e.log_mark()
        if slide:
            e.cmd(f"down {x} {y}")
            e.cmd("ff 200")
            e.cmd(f"move {x + slide} {y}")
            e.cmd("ff 700")
            e.cmd("up")
        else:
            e.cmd(f"tap {x} {y} {hold}")
        e.cmd("ff 300")
        time.sleep(0.3)
        return [f for f in e.fx_since(mark) if '"seen"' not in f]
    plugs = ncards - 2
    PLUG_Y = 233 - 80 + 2 * 96  # third row: Lamp Plug (rows 1-2 are Workstation and Desk, metered-only)
    for y, nm in ((233 - 80, "Workstation"), (233 + 16, "Desk")):
        fx = hold_test(CTL, plugs, 233, y, 900)
        e.check(f"metered-only: holding {nm} never switches it", not fx, f"FX: {fx}", "critical")
        fx = hold_test(CTL, plugs, 233, y, 70)
        e.check(f"metered-only: tapping {nm} sends nothing", not fx, f"FX: {fx}", "critical")
    fx = hold_test(CTL, plugs, 233, PLUG_Y, 70)
    e.check("hold: a quick tap on a plug row does nothing", not fx, f"FX: {fx}", "critical")
    fx = hold_test(CTL, plugs, 233, PLUG_Y, 750)
    e.check("hold: holding a plug row 750 ms switches it", any("'power'" in f or '"power"' in f for f in fx), f"FX: {fx[:2]}", "critical")
    fx = hold_test(CTL, plugs, 233, PLUG_Y, 0, slide=60)
    e.check("hold: holding then sliding away cancels", not fx, f"FX: {fx}", "major")
    fx = hold_test(CTL, plugs, 233, PLUG_Y, 0, slide=20)
    e.check("hold: a small wobble (20 px) during the hold still confirms", any('"power"' in f for f in fx), f"FX: {fx}", "minor")
    fx = hold_test(7, 3, 233, 89, 70)
    e.check("hold: a quick tap on LOCK (macros tile) does nothing", not fx, f"FX: {fx}", "critical")
    fx = hold_test(7, 3, 233, 89, 750)
    e.check("hold: holding LOCK 750 ms sends the macro", any("tile_action" in f for f in fx), f"FX: {fx}", "critical")
    e.home(); e.cmd(f"goto {CTL}"); e.cmd(f"tile {plugs}"); e.cmd("ff 300")
    e.cmd(f"down 233 {PLUG_Y}"); e.cmd("ff 350")
    e.shot("07b_hold_ring", "holding the Lamp Plug row: the confirm ring fills in the centre (Desk / Workstation are read-outs)")
    e.cmd("up"); e.cmd("ff 300")

    # ---------- 8. Home controls stack: paging + direct device control ----------
    e.home()
    e.cmd("swipe %d %d %d %d" % SW["down"]); e.cmd("ff 400")
    st = e.state()
    e.check("controls: opening the stack lands on the first card (a light)", st["screen"] == CTL and st["card"] == 0,
            f"screen {SCREENS[st['screen']]} card {st['card']}/{st['cards']}", "major")
    seen = [st["card"]]
    for i in range(st["cards"] + 1):  # finger down = next card up the stack; one extra at the end
        e.cmd("swipe %d %d %d %d" % SW["down"]); e.cmd("ff 400")
        st = e.state(); seen.append(st["card"] if st["screen"] == CTL else -1)
        if i < 3:
            e.shot(f"08_controls_card{st['card']}", f"Home controls card {st['card'] + 1} of {st['cards']}")
    e.check("controls: swiping down pages through every card and stops at the last", seen[-1] == st["cards"] - 1
            and sorted(set(seen)) == list(range(st["cards"])), f"cards seen: {seen}", "major")
    for _ in range(st["cards"] - 1):
        e.cmd("swipe %d %d %d %d" % SW["up"]); e.cmd("ff 400")
    st = e.state()
    e.check("controls: swiping up walks back to the first card", st["screen"] == CTL and st["card"] == 0, f"card {st['card']}", "major")
    e.cmd("swipe %d %d %d %d" % SW["up"]); e.cmd("ff 400")
    e.check("controls: swiping up on the first card goes home", e.state()["screen"] == HOME, SCREENS[e.state()["screen"]], "major")
    # light card: bulb tap toggles, ring drag dims, a tap in the middle does nothing
    def ctl_fx(card, *cmds):
        e.cmd("scenario home")  # fresh device state: an earlier test may have switched the light off
        e.cmd("ff 8000")  # ...and let any optimistic (pending) value from earlier taps settle
        e.home(); e.cmd(f"goto {CTL}"); e.cmd(f"tile {card}"); e.cmd("ff 300")
        mark = e.log_mark()
        for c in cmds:
            e.cmd(c)
        e.cmd("ff 400"); time.sleep(0.3)
        return [f for f in e.fx_since(mark) if '"seen"' not in f]
    def ring(pct):
        a = math.radians(210 + pct * 3)
        return int(233 + 205 * math.sin(a)), int(233 - 205 * math.cos(a))
    p0, p1, p2 = ring(72), ring(55), ring(40)
    fx = ctl_fx(0, f"down {p0[0]} {p0[1]}", "ff 80", f"move {p1[0]} {p1[1]}", "ff 80", f"move {p2[0]} {p2[1]}", "ff 80", "up")
    e.check("controls: dragging the ring dims the light (one command on release)",
            sum('"light"' in f for f in fx) == 1 and e.state()["screen"] == CTL, f"FX: {fx}", "critical")
    fx = ctl_fx(0, "tap 233 305")
    e.check("controls: tapping the bulb switches the light", any('"power"' in f for f in fx), f"FX: {fx}", "critical")
    fx = ctl_fx(0, "tap 233 200")
    e.check("controls: a tap on the number does nothing", not fx, f"FX: {fx}", "major")
    fx = ctl_fx(ncards - 1, "tap 233 361")
    e.check("controls: tapping the purifier pill cycles its mode", any("fan_mode" in f for f in fx), f"FX: {fx}", "major")

    # ---------- 8c. apps: Music, Cinema and Lights colour own their swipes ----------
    def fx_of(*cmds):
        mark = e.log_mark()
        for c in cmds:
            e.cmd(c)
        e.cmd("ff 300"); time.sleep(0.3)
        return [f for f in e.fx_since(mark) if '"seen"' not in f]
    e.home(); e.cmd("goto 2"); e.cmd("ff 300")
    fx = fx_of("swipe %d %d %d %d" % SW["left"])
    e.check("app Music: swipe left = next track, stays in Music",
            any('"next"' in f for f in fx) and e.state()["screen"] == 2, f"FX {fx} -> {SCREENS[e.state()['screen']]}", "major")
    fx = fx_of("swipe 233 330 233 150 200")
    e.check("app Music: swipe up = volume up", any("volume_set" in f for f in fx), f"FX {fx}", "major")
    e.cmd("button short"); e.cmd("ff 300")
    e.check("app Music: the BOOT button goes back home", e.state()["screen"] == HOME, SCREENS[e.state()["screen"]], "critical")
    e.cmd("goto 2"); e.cmd("ff 300")
    e.cmd("swipe 50 233 300 240 220"); e.cmd("ff 300")
    e.check("app Music: a swipe in from the left rim goes back home", e.state()["screen"] == HOME,
            SCREENS[e.state()["screen"]], "critical")
    e.cmd("goto 2"); e.cmd("ff 300")
    e.cmd("swipe 150 233 400 240 220"); e.cmd("ff 300")
    e.check("app Music: the same swipe from mid-screen is 'previous track', not back", e.state()["screen"] == 2,
            SCREENS[e.state()["screen"]], "major")
    # cinema: skip intro, subtitles, seek by swipe, BOOT leaves
    e.home(); e.fixture("movie_play_intro"); e.cmd("ff 3500")  # let the Music toasts clear first
    e.shot("09_movie_skip_intro", "Cinema app while the intro plays: SKIP INTRO over the cat")
    n = e.stale_px()
    e.check("redraw: the Cinema app matches a full redraw", n < 200, f"{n} stale px", "critical")
    fx = fx_of("tap 233 223")
    e.check("app Cinema: tapping SKIP INTRO seeks to the end of the intro",
            any('"seek"' in f and "92" in f for f in fx), f"FX {fx}", "critical")
    e.cmd("ff 1500")
    e.shot("09_movie_after_skip", "after the skip: the button is gone")
    fx = fx_of("swipe 233 330 233 150 200")
    e.check("app Cinema: swipe up toggles subtitles", any('"subs"' in f for f in fx), f"FX {fx}", "major")
    fx = fx_of("swipe %d %d %d %d" % SW["left"])
    e.check("app Cinema: swipe left does not seek (no seek controls on the board) and stays in the film",
            not any('seek' in f for f in fx) and e.state().get("movie") is True, f"FX {fx}", "major")
    fx = fx_of("shake right")
    e.check("app Cinema: a double flick right does not seek", not any('seek' in f for f in fx), f"FX {fx}", "minor")
    e.shot("09_movie_no_seek", "Cinema without the -10 / +30 buttons")
    # double tap on the cat: lights scene (Bedside 72/100 is on in the mock home -> 20), again -> back to 72
    e.cmd("scenario home"); e.cmd("ff 200")
    fx = fx_of("tap 233 229 60", "tap 233 229 60")
    e.check("app Cinema: double-tap the cat dims the lights that are on to 20%",
            any('"light"' in f and "light.bedside" in f and '"brightness":20' in f for f in fx)
            and not any('"pause"' in f for f in fx), f"FX {fx}", "critical")
    e.check("app Cinema: the lights scene never touches plugs or metered devices",
            not any('"power"' in f for f in fx), f"FX {fx}", "critical")
    e.shot("09_movie_lights_scene", "double-tap: lights to 20%")
    fx = fx_of("ff 900", "tap 233 229 60", "tap 233 229 60")
    e.check("app Cinema: double-tap again puts the lights back as they were",
            any("light.bedside" in f and '"brightness":72' in f for f in fx), f"FX {fx}", "critical")
    fx = fx_of("ff 900", "tap 233 229 60", "ff 600")
    e.check("app Cinema: a single tap on the cat still pauses (after the double-tap window)",
            any('"pause"' in f for f in fx), f"FX {fx}", "major")
    fx_of("ff 900", "tap 233 229 60", "ff 600")  # play again
    e.cmd("button short"); e.cmd("ff 400")
    st = e.state()
    e.check("app Cinema: BOOT leaves the app to home while the film plays on", st["screen"] == HOME and not st.get("movie"),
            json.dumps({k: st.get(k) for k in ("screen", "movie")}), "critical")
    e.cmd("button short"); e.cmd("ff 400")
    e.check("app Cinema: BOOT on home goes back into the film", e.state().get("movie") is True,
            json.dumps({"movie": e.state().get("movie")}), "major")
    e.cmd("swipe 50 233 300 240 220"); e.cmd("ff 400")
    e.check("app Cinema: a swipe in from the left rim leaves it too", e.state().get("movie") is False,
            json.dumps({"movie": e.state().get("movie")}), "major")
    # the film ends while dimmed: lights come back by themselves
    e.cmd("button short"); e.cmd("ff 900"); fx_of("tap 233 229 60", "tap 233 229 60")
    mark = e.log_mark()
    e.fixture("movie_stop"); e.cmd("ff 300"); time.sleep(0.3)
    fx = [f for f in e.fx_since(mark) if "light.bedside" in f]
    e.check("app Cinema: when the film ends the dimmed lights are restored", any('"brightness":72' in f for f in fx), f"FX {fx}", "major")
    # ---------- night sleep: always on by day; at night the panel sleeps after 10 min untouched ----------
    e.fixture("agents_none"); e.fixture("movie_stop"); e.home(); e.cmd("night off"); e.cmd("ff 620000")
    e.check("night sleep: by day the screen stays on however long it's idle", e.state()["bright"] > 0,
            f"bright {e.state()['bright']}", "major")
    e.cmd("tap 233 233"); e.cmd("ff 300"); e.cmd("night on"); e.cmd("ff 540000")
    e.check("night sleep: at night, still on after 9 min untouched", e.state()["bright"] > 0,
            f"bright {e.state()['bright']}", "minor")
    e.cmd("ff 70000")
    e.check("night sleep: at night, the panel sleeps after 10 min untouched", e.state()["bright"] == 0,
            f"bright {e.state()['bright']}", "major")
    scr = e.state()["screen"]
    fx = fx_of("tap 233 330")
    e.check("night sleep: a touch wakes it and does nothing else", e.state()["bright"] > 0 and not fx
            and e.state()["screen"] == scr, f"bright {e.state()['bright']} FX {fx}", "critical")
    e.fixture("agents"); e.cmd("ff 300"); e.cmd("ff 620000")
    e.check("night sleep: never while an agent waits for input", e.state()["bright"] > 0,
            f"bright {e.state()['bright']}", "major")
    e.fixture("agents_none"); e.home(); e.fixture("movie_play_intro"); e.cmd("ff 620000")
    e.check("night sleep: never while a film plays", e.state()["bright"] > 0, f"bright {e.state()['bright']}", "major")
    e.fixture("movie_stop"); e.cmd("night auto"); e.cmd("ff 300"); e.home(); e.cmd("ff 300")
    # ---------- needs-you: an agent waits (fixture "agents": homebot-bot is waiting) ----------
    e.fixture("agents"); e.home(); e.cmd("ff 1500")
    e.shot("10_needs_you", "home while an agent waits: pulsing 'needs you' pill")
    fx = fx_of("tap 233 339")
    e.check("needs-you: tapping the pill brings the waiting session forward (focus only)",
            any('"focus_session"' in f and '"s1"' in f for f in fx), f"FX {fx}", "critical")
    e.check("needs-you: nothing is approved or sent besides focus", all('focus_session' in f or '"seen"' in f for f in fx),
            f"FX {fx}", "critical")
    fx = fx_of("button short")
    e.check("needs-you: BOOT on home focuses the waiting agent when no film is on",
            any('"focus_session"' in f for f in fx), f"FX {fx}", "major")
    e.fixture("popin_waiting"); e.cmd("ff 600")
    e.shot("10_popin_waiting", "the 'wants input' pop-in")
    fx = fx_of("tap 233 357")
    e.check("needs-you: tapping the 'wants input' pop-in focuses that session too",
            any('"focus_session"' in f and '"s1"' in f for f in fx), f"FX {fx}", "major")
    e.cmd("ff 800")
    # ---------- Agents 2.0: results, today's recap, real limits ----------
    ROW = {0: "tap 233 151", 1: "tap 233 241", 2: "tap 233 331"}
    def crew(fix="agents"):
        e.fixture(fix); e.home(); e.cmd("goto 5"); e.cmd("ff 300")
    def view():
        st = e.state()
        return st["screen"], st["crew_view"]
    crew(); e.shot("12_agents_list", "agents: needs you first, results, today, real limits")
    fx = fx_of(ROW[0])
    e.check("agents: one tap on a waiting row still focuses it", any('"focus_session"' in f and '"s1"' in f for f in fx)
            and view() == (5, 0), f"FX {fx} view {view()}", "critical")
    fx = fx_of(ROW[2])
    e.check("agents: tapping a finished row shows what it did and sends nothing", view() == (5, 1) and not fx, f"{view()} FX {fx}", "critical")
    e.cmd("ff 3500"); e.shot("12_agents_result", "what a finished agent did")
    n = e.stale_px()
    e.check("redraw: the result page matches a full redraw", n < 200, f"{n} stale px", "major")
    _, small = audit_targets(e, "CREW_RESULT")
    e.check("agents: every target on the result page is finger-sized", not small, str(small)[:200], "major")
    fx = fx_of("tap 233 363")
    e.check("agents: 'Open on Mac' focuses that session, and only that", len(fx) == 1 and '"focus_session"' in fx[0] and '"s2"' in fx[0],
            f"FX {fx}", "critical")
    e.cmd("button short"); e.cmd("ff 300")
    e.check("agents: BOOT goes from a result back to the list", view() == (5, 0), str(view()), "major")
    e.cmd(ROW[2]); e.cmd("ff 200"); e.cmd("swipe %d %d %d %d" % SW["left"]); e.cmd("ff 300")
    v1 = view(); e.cmd("swipe %d %d %d %d" % SW["left"]); e.cmd("ff 300")
    e.check("agents: a swipe goes back one level, the next one home", v1 == (5, 0) and view()[0] == HOME, f"{v1} then {view()}", "major")
    crew(); fx = fx_of("tap 233 80")
    e.check("agents: tapping the header opens today's recap", view() == (5, 2) and not fx, f"{view()} FX {fx}", "major")
    e.cmd("ff 300"); e.shot("12_agents_today", "today's recap with the 24 h ring")
    n = e.stale_px()
    e.check("redraw: today's recap matches a full redraw", n < 200, f"{n} stale px", "major")
    e.cmd("tap 233 300"); e.cmd("ff 200")
    e.check("agents: a tap leaves the recap", view() == (5, 0), str(view()), "minor")
    e.cmd(ROW[2]); e.cmd("ff 200"); e.fixture("agents_long"); e.cmd("ff 300"); time.sleep(0.2)
    e.check("agents: a result whose session is gone falls back to the list", view() == (5, 0), str(view()), "critical")
    e.shot("12_agents_no_limits", "no real limits known: the 24 h ring instead of invented percentages")
    crew("agents_old_hub")
    e.check("agents: an older hub (no results, no totals) still works", view() == (5, 0) and not fx_of("tap 233 80") and view() == (5, 0), str(view()), "major")
    for pop, want in (("popin_done", (5, 1)), ("popin_recap", (5, 2))):
        e.fixture("agents"); e.home(); e.fixture(pop); e.cmd("ff 600"); fx = fx_of("tap 233 357")
        e.check(f"agents: tapping the {pop[6:]} pop-in opens it, no focus", view() == want and not any("focus" in f for f in fx),
                f"{view()} FX {fx}", "major")
    crew(); e.cmd("ff 120000"); e.fixture("agents_long"); e.cmd("ff 20000")
    s1 = view(); e.cmd("ff 45000")
    e.check("dwell: when the last agent finishes, Agents stays a minute to read it, then goes home",
            s1 == (5, 0) and view()[0] == HOME, f"after 20 s {s1}, after 65 s {view()}", "major")
    e.fixture("limit_hit"); e.home(); e.cmd("ff 600"); e.shot("12_limit_hit", "home when the 5-hour limit is used up")
    e.fixture("agents"); e.cmd("ff 300")
    # ---------- setup: overlay, BOOT 5 s, demo data ----------
    e.cmd("setup_screen show")
    e.shot("11_setup_screen", "setup: join the board's Wi-Fi by QR, then open the page")
    e.check("setup: the overlay shows", e.state().get("setup_screen") is True, "", "major")
    e.cmd("tap 233 403"); e.cmd("ff 200")
    e.check("setup: 'Later' closes it", e.state().get("setup_screen") is False, "", "major")
    e.home(); e.cmd("button down"); e.cmd("ff 5400"); e.cmd("button up"); e.cmd("ff 200")
    e.check("setup: holding BOOT for 5 s asks for setup mode", e.state().get("setup_requested") is True, "", "major")
    e.cmd("scenario demo"); e.cmd("demo_tick 70000"); e.home(); e.cmd("ff 800")
    e.shot("11_demo_home", "demo mode (fresh board, nothing configured): sample data")
    e.cmd(f"goto {CTL}"); e.cmd("tile 0"); e.cmd("ff 1200")
    e.shot("11_demo_controls", "demo mode: controls work on sample lights")
    e.fixture("agents"); e.cmd("scenario home"); e.cmd("ff 300")
    e.fixture("movie_stop"); e.cmd("ff 300")
    # lights colour: from the Table Lamp card (WiZ: whites + colours)
    e.cmd("scenario home"); e.cmd("ff 300")
    e.home(); e.cmd(f"goto {CTL}"); e.cmd("tile 1"); e.cmd("ff 1200")  # the card change animates
    e.shot("09_light_card_colour_btn", "light card with the colour button under the bulb")
    n = e.stale_px()
    e.check("redraw: the light card matches a full redraw after paging the stack", n < 200, f"{n} stale px", "critical")
    e.cmd("tap 233 397"); e.cmd("ff 400")
    e.check("app Colour: the palette button opens the colour app", e.state()["screen"] == 1, SCREENS[e.state()["screen"]], "critical")
    e.shot("09_colour_warm", "Lights colour app: Table Lamp, first sphere")
    for _ in range(4):
        e.cmd("swipe %d %d %d %d" % SW["left"]); e.cmd("ff 250")
    e.cmd("ff 400")
    e.shot("09_colour_red", "four swipes on: Red")
    fx = fx_of("tap 233 227")
    e.check("app Colour: tapping the sphere sets the colour (one command)", sum('"color"' in f for f in fx) == 1, f"FX {fx}", "critical")
    e.cmd("swipe 233 330 233 150 200"); e.cmd("ff 3500")  # past the "set" toast
    e.shot("09_colour_bedside", "swipe up: the next light (Bedside, Tapo: whites only)")
    seen = set()
    for _ in range(8):
        fx = fx_of("tap 233 227")
        seen |= {"rgb" if '"rgb"' in f else "kelvin" for f in fx if '"color"' in f}
        e.cmd("swipe %d %d %d %d" % SW["left"]); e.cmd("ff 200")
    e.check("app Colour: a whites-only bulb is never sent a colour", seen == {"kelvin"}, f"sent: {sorted(seen)}", "critical")
    e.cmd("button short"); e.cmd("ff 400")
    e.check("app Colour: BOOT goes back to the light card", e.state()["screen"] == CTL, SCREENS[e.state()["screen"]], "major")
    e.cmd("button long"); e.cmd("ff 300")
    e.check("BOOT long press goes home from anywhere", e.state()["screen"] == HOME, SCREENS[e.state()["screen"]], "major")

    # ---------- 8b. album-art theme on Music ----------
    def play_px():
        img = frame_image(e)
        return img.getpixel((233, 233 + 38 - 30))  # inside the play button, above the icon
    e.home(); e.cmd("goto 2"); e.cmd("ff 300")
    before = play_px()
    e.fixture("theme_warm"); e.cmd("ff 300"); time.sleep(0.2)
    warm = play_px()
    e.shot("08b_music_theme_warm", "Music themed from a warm album cover (accent #ff5a4d)")
    e.fixture("theme_reset"); e.cmd("ff 300"); time.sleep(0.2)
    after = play_px()
    e.check("theme: an album-art accent recolours the Music card", warm[0] > 200 and warm[2] < 120 and warm != before,
            f"play button {before} -> {warm}", "major")
    e.check("theme: a null accent puts the default back", after == before, f"after reset {after} (default {before})", "minor")

    # ---------- 9. redraw cost per screen (proxy for frame time on the board) ----------
    for scr in (HOME, 2, 5, CTL, 7):
        e.cmd(f"goto {scr}")
        e.cmd("ff 500")
        e.state()
        time.sleep(2.0)
        st = e.state()
        e.results["redraw"][SCREENS[scr]] = {"px_per_s": st["px_per_s"], "flushes_per_s": st["flushes_per_s"]}
        full = st["px_per_s"] / (W * H)
        e.check(f"perf {SCREENS[scr]}: idle redraw < 2 full frames/s", full < 2.0,
                f"{st['px_per_s'] / 1000:.0f} kpx/s = {full:.1f} full screens/s ({st['flushes_per_s']} flushes/s)", "minor")
    e.home()

    json.dump(e.results, open(os.path.join(out, "results.json"), "w"), indent=1)
    fails = [c for c in e.results["checks"] if not c["ok"]]
    with open(os.path.join(out, "report.md"), "w") as f:
        f.write("# HomeBot Bot UX run\n\n")
        for sev in ("critical", "major", "minor", "info"):
            for c in [c for c in fails if c["severity"] == sev]:
                f.write(f"- **{sev}** {c['name']}: {c['detail']}\n")
        f.write("\n## Steps\n\n")
        for s in e.results["steps"]:
            f.write(f"- `{s['name']}.png` [{s['screen']}] {s['note']}\n")
    print(f"\n{len(fails)} findings / {len(e.results['checks'])} checks -> {out}/report.md")
    return [c for c in fails if c["severity"] == "critical"]


if __name__ == "__main__":
    main()
