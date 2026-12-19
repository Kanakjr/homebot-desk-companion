#!/usr/bin/env python3
"""Record tap gestures from the board in one guided session.

  uv run --with pyserial tools/gestures/recorder.py            # board on the first /dev/cu.usbmodem*
  python3 tools/gestures/recorder.py --fake                    # no board: synthetic taps (to try the tool)

Open http://127.0.0.1:8490 and press Start. It is one continuous recording: the page shows one gesture at a
time in big letters and counts your taps live. Do it 5 times, about a second apart; after the 5th it waits a
moment and moves on by itself. The "noise" steps (typing, mouse, bumping the desk) just run for 10 s while
you do that normally. Redo repeats the current gesture; Skip moves on.

At the end (or Stop) the whole recording is saved to build/gestures-sessions/<time>.csv with a label
column, and split per gesture into build/gestures/<label>/<time>.csv. Then: python3 tools/gestures/analyze.py

The board side is src/imu_stream.cpp: "imu on" streams ~500 Hz raw lines "I,t_us,ax,ay,az,gx,gy,gz".
"""
import argparse
import collections
import glob
import json
import math
import os
import random
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

LSB_G, LSB_DPS = 4096.0, 64.0
EVT_JERK_G = 0.15   # live tap counter: sample-to-sample accel change (rest noise is ~0.002 g)
EVT_GAP_US = 120_000

# (label, what to do, how: "taps" counts to 5 / "timed" runs 10 s)
STEPS = [
    ("tap-right", "Tap the RIGHT side of the board", "taps"),
    ("tap-left", "Tap the LEFT side", "taps"),
    ("tap-top", "Tap the TOP edge", "taps"),
    ("tap-bottom", "Tap the BOTTOM edge", "taps"),
    ("knock-back", "Knock on the monitor right BEHIND the board", "taps"),
    ("double-tap-right", "DOUBLE-tap the right side (tap-tap)", "taps"),
    ("noise-typing", "Just type normally", "timed"),
    ("noise-mouse", "Use the mouse / trackpad normally", "timed"),
    ("noise-desk", "Bump the desk, put a mug down", "timed"),
    ("noise-screen-tap", "Tap the touch screen like you normally would", "timed"),
]

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
OUT = os.path.join(ROOT, "build", "gestures")
SESS = os.path.join(ROOT, "build", "gestures-sessions")


class Stream:
    def __init__(self):
        self.lock = threading.Lock()
        self.ring = collections.deque(maxlen=500 * 6)
        self.rate = 0.0
        self.count = 0
        self.last_rx = 0.0
        self.status = "starting"
        self.prev = None
        self.events = collections.deque(maxlen=200)  # t_us of live-detected taps
        self.session = None  # list of samples while recording
        self.marks = []  # (t_us, label): label applies from t_us until the next mark

    def add(self, s):
        with self.lock:
            if self.prev is not None:
                j = math.dist(s[1:4], self.prev[1:4])
                if j >= EVT_JERK_G and (not self.events or s[0] - self.events[-1] > EVT_GAP_US):
                    self.events.append(s[0])
            self.prev = s
            self.ring.append(s)
            self.count += 1
            self.last_rx = time.time()
            if self.session is not None:
                self.session.append(s)

    def now_us(self):
        return self.prev[0] if self.prev else 0


def parse(line):
    if not line.startswith("I,"):
        return None
    p = line.strip().split(",")
    if len(p) != 8:
        return None
    try:
        t = int(p[1])
        v = [int(x) for x in p[2:]]
    except ValueError:
        return None
    return (t, v[0] / LSB_G, v[1] / LSB_G, v[2] / LSB_G, v[3] / LSB_DPS, v[4] / LSB_DPS, v[5] / LSB_DPS)


def serial_reader(st, port):
    import serial  # pyserial: uv run --with pyserial ...
    while True:
        try:
            ser = serial.Serial()
            ser.port, ser.baudrate, ser.timeout = port, 115200, 0.2
            ser.dtr = ser.rts = False  # opening with DTR/RTS asserted can reset the ESP32-S3
            ser.open()
            with ser:
                st.status = f"connected {port}"
                ser.write(b"imu on\n")
                last_on = time.time()
                buf = b""
                while True:
                    buf += ser.read(4096)
                    *lines, buf = buf.split(b"\n")
                    for raw in lines:
                        s = parse(raw.decode("ascii", "replace"))
                        if s:
                            st.add(s)
                    # the board stops streaming after 10 minutes; "on" again is harmless while it runs
                    if time.time() - last_on > 60 or time.time() - st.last_rx > 2:
                        ser.write(b"imu on\n")
                        last_on = time.time()
        except Exception as e:  # noqa: BLE001  (unplugged, busy port...)
            st.status = f"serial: {e}"
            time.sleep(1.0)


def fake_reader(st):
    """Synthetic 500 Hz stream: gravity on -x, noise, and a tap-like burst every ~1.1 s."""
    st.status = "fake board"
    t0 = time.time()
    k = 0
    next_tap = 1.0
    while True:
        now = time.time() - t0
        while k / 500 < now:
            tt = k / 500
            ax, ay, az = -1 + random.gauss(0, 0.002), random.gauss(0, 0.002), random.gauss(0, 0.002)
            gx, gy, gz = (random.gauss(0, 0.3) for _ in range(3))
            dt = tt - next_tap
            if 0 <= dt < 0.06:
                amp = 1.2 * math.exp(-dt / 0.008) * math.cos(2 * math.pi * 90 * dt)
                ay += amp
                gx += 50 * amp
            elif dt >= 0.06:
                next_tap += 1.1
            st.add((int(tt * 1e6), ax, ay, az, gx, gy, gz))
            k += 1
        time.sleep(0.01)


def save_session(st):
    """Write the whole session (with labels) and one file per gesture. Returns a summary."""
    with st.lock:
        data, marks = st.session or [], list(st.marks)
        st.session, st.marks = None, []
    if not data or not marks:
        return {"ok": False, "error": "nothing recorded"}
    stamp = time.strftime("%Y%m%d-%H%M%S")
    rows, mi = [], 0
    for s in data:  # marks are in time order: walk them alongside the samples
        while mi + 1 < len(marks) and marks[mi + 1][0] <= s[0]:
            mi += 1
        rows.append((s, marks[mi][1] if s[0] >= marks[0][0] else "_gap"))
    os.makedirs(SESS, exist_ok=True)
    path = os.path.join(SESS, stamp + ".csv")
    with open(path, "w") as f:
        f.write("t_us,ax,ay,az,gx,gy,gz,label\n")
        for s, lab in rows:
            f.write("%d,%.5f,%.5f,%.5f,%.3f,%.3f,%.3f,%s\n" % (*s, lab))
    per = collections.defaultdict(list)
    for s, lab in rows:
        if not lab.startswith("_"):
            per[lab].append(s)
    for lab, ss in per.items():
        os.makedirs(os.path.join(OUT, lab), exist_ok=True)
        with open(os.path.join(OUT, lab, stamp + ".csv"), "w") as f:
            f.write("t_us,ax,ay,az,gx,gy,gz\n")
            for s in ss:
                f.write("%d,%.5f,%.5f,%.5f,%.3f,%.3f,%.3f\n" % s)
    return {"ok": True, "file": os.path.relpath(path, ROOT), "samples": len(data),
            "gestures": {lab: round(len(ss) / 500, 1) for lab, ss in per.items()}}


PAGE = r"""<!doctype html><html><head><meta charset=utf-8><title>Gesture recorder</title>
<meta name=viewport content="width=device-width,initial-scale=1"><style>
body{margin:0;background:#0b0a10;color:#ece8e3;font:16px system-ui;display:flex;flex-direction:column;height:100vh}
header{padding:14px 20px;display:flex;gap:14px;align-items:center;border-bottom:1px solid #2a2633}
header .muted{margin-left:auto}.muted{color:#8a847e;font-size:13px}
#stage{padding:22px 20px 8px;text-align:center}
#step{font-size:13px;letter-spacing:.12em;text-transform:uppercase;color:#8a847e}
#what{font-size:clamp(26px,4.5vw,44px);font-weight:750;margin:8px 0 4px;line-height:1.15}
#hint{color:#a8a29b;min-height:22px}
#dots{display:flex;gap:14px;justify-content:center;margin:18px 0 6px}
#dots i{width:34px;height:34px;border-radius:50%;border:2px solid #3a3642;transition:.15s}
#dots i.on{background:#f5b971;border-color:#f5b971;box-shadow:0 0 18px #f5b97188}
#bar{height:8px;border-radius:4px;background:#1b1823;max-width:420px;margin:18px auto 0;overflow:hidden;display:none}
#bar b{display:block;height:100%;width:0;background:#5fd4e6;transition:width .2s linear}
.btns{display:flex;gap:10px;justify-content:center;margin:16px 0 4px}
button{padding:12px 22px;border:0;border-radius:12px;font:650 15px system-ui;cursor:pointer;background:#1f1c25;color:#ece8e3}
button.go{background:#f5b971;color:#1a1208;font-size:18px;padding:16px 34px}button:disabled{opacity:.35;cursor:default}
canvas{flex:1;margin:10px 20px 18px;background:#0f0d14;border-radius:14px;min-height:160px}
#list{display:flex;gap:6px;justify-content:center;flex-wrap:wrap;margin-top:10px}
#list span{font-size:12px;padding:4px 9px;border-radius:999px;background:#1b1823;color:#77716b}
#list span.cur{background:#f5b971;color:#1a1208}#list span.done{color:#34d399}
</style></head><body>
<header><b>Gesture recorder</b><span class=muted id=st>…</span></header>
<div id=stage>
  <div id=step>One recording, one gesture at a time</div>
  <div id=what>Press Start, then just follow the screen</div>
  <div id=hint>Each tap gesture: 5 times, about a second apart. Hold still in between.</div>
  <div id=dots></div><div id=bar><b></b></div>
  <div class=btns><button class=go id=start>Start</button><button id=redo disabled>Redo this one</button>
  <button id=skip disabled>Skip</button><button id=stop disabled>Stop &amp; save</button></div>
  <div id=list></div>
</div>
<canvas id=c></canvas>
<script>
const STEPS=__STEPS__, TARGET=5, GROUP_MS=450, DONE_QUIET_MS=1300, TIMED_MS=10000, GAP_MS=2200;
let i=-1, phase='idle', phaseT=0, running=false;
const $=id=>document.getElementById(id);
function list(){ $('list').innerHTML=STEPS.map((s,k)=>`<span class="${k==i?'cur':k<i?'done':''}">${s[0]}</span>`).join('') }
list();
function dots(n){ $('dots').innerHTML=Array.from({length:TARGET},(_,k)=>`<i class="${k<n?'on':''}"></i>`).join('') }
async function post(p,b){return (await fetch(p,{method:'POST',body:JSON.stringify(b||{})})).json()}
function show(){
  const s=STEPS[i]; $('step').textContent=`Gesture ${i+1} of ${STEPS.length} · ${s[0]}`;
  $('what').textContent=s[1]; list();
  if(s[2]=='taps'){ $('dots').style.display='flex'; $('bar').style.display='none'; dots(0) }
  else { $('dots').style.display='none'; $('bar').style.display='block'; $('bar').firstChild.style.width='0' }
}
async function begin(k){
  i=k; if(i>=STEPS.length) return finish();
  show(); phase='gap'; phaseT=performance.now();
  $('hint').textContent='Get ready…'; await post('/mark',{label:'_gap'});
}
async function go(){ phase='go'; phaseT=performance.now(); await post('/mark',{label:STEPS[i][0]});
  $('hint').textContent= STEPS[i][2]=='taps' ? 'Go! 5 times, about a second apart' : 'Go! Keep doing it normally…' }
async function finish(){
  running=false; phase='idle'; ['redo','skip','stop'].forEach(b=>$(b).disabled=true); $('start').disabled=false;
  $('start').textContent='Start again';
  const r=await post('/session/stop'); $('step').textContent='Saved';
  $('what').textContent=r.ok?'All done, thanks!':'Not saved: '+r.error;
  $('hint').textContent=r.ok?r.file:''; $('dots').style.display='none'; $('bar').style.display='none'; i=STEPS.length; list();
}
$('start').onclick=async()=>{ const r=await post('/session/start'); if(!r.ok){$('hint').textContent=r.error;return}
  running=true; $('start').disabled=true; ['redo','skip','stop'].forEach(b=>$(b).disabled=false); begin(0) };
$('redo').onclick=async()=>{ await post('/redo'); begin(i) };
$('skip').onclick=()=>begin(i+1);
$('stop').onclick=finish;
async function tick(){
  const r=await (await fetch('/info')).json();
  $('st').textContent=r.status+' · '+r.rate.toFixed(0)+' Hz';
  if(!running) return;
  const now=performance.now(), s=STEPS[i];
  if(phase=='gap' && now-phaseT>GAP_MS) return go();
  if(phase!='go') return;
  if(s[2]=='timed'){ const f=Math.min(1,(now-phaseT)/TIMED_MS); $('bar').firstChild.style.width=(f*100)+'%';
    if(f>=1) begin(i+1); return }
  // group taps closer than GROUP_MS (so a double tap counts once)
  const ev=r.events_ms; let groups=0,last=-1e9; for(const t of ev){ if(t-last>GROUP_MS) groups++; last=t }
  dots(groups);
  if(groups>=TARGET){ if(r.quiet_ms>DONE_QUIET_MS){ $('hint').textContent='Got it'; begin(i+1) } else $('hint').textContent='Got 5, hold still…' }
}
setInterval(tick,150);
if(location.search.includes('autostart')) setTimeout(()=>$('start').click(),400);  // for screenshots
const cv=$('c'),cx=cv.getContext('2d');
async function plot(){const r=await (await fetch('/recent')).json();const W=cv.width=cv.clientWidth*devicePixelRatio,H=cv.height=cv.clientHeight*devicePixelRatio;
cx.clearRect(0,0,W,H);const n=r.length;if(n<2)return;const sx=W/(n-1);
function line(f,col,sc,off){cx.strokeStyle=col;cx.lineWidth=1.5*devicePixelRatio;cx.beginPath();r.forEach((s,k)=>{const y=H*off-f(s,k)*sc*H;k?cx.lineTo(k*sx,y):cx.moveTo(0,y)});cx.stroke()}
const m=k=>r.reduce((a,s)=>a+s[k],0)/n;const b=[0,m(1),m(2),m(3)];
line(s=>s[1]-b[1],'#ff6b6b',.15,.35);line(s=>s[2]-b[2],'#5fd4e6',.15,.35);line(s=>s[3]-b[3],'#a3e635',.15,.35);
line((s,k)=>k?Math.hypot(s[1]-r[k-1][1],s[2]-r[k-1][2],s[3]-r[k-1][3]):0,'#f5b971',.3,.9)}
setInterval(plot,120);
</script></body></html>"""


def make_handler(st):
    class H(BaseHTTPRequestHandler):
        def log_message(self, *a):
            pass

        def _json(self, obj, code=200):
            b = json.dumps(obj).encode()
            self.send_response(code)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(b)))
            self.end_headers()
            self.wfile.write(b)

        def do_GET(self):
            if self.path.split("?")[0] == "/":
                b = PAGE.replace("__STEPS__", json.dumps(STEPS)).encode()
                self.send_response(200)
                self.send_header("Content-Type", "text/html")
                self.end_headers()
                self.wfile.write(b)
            elif self.path == "/recent":
                with st.lock:
                    r = list(st.ring)[-1000:]  # last 2 s
                self._json([[s[0], *[round(x, 4) for x in s[1:]]] for s in r[::2]])
            elif self.path == "/info":
                with st.lock:
                    now = st.now_us()
                    since = st.marks[-1][0] if st.marks else now
                    ev = [(t - since) // 1000 for t in st.events if t >= since]
                    quiet = (now - st.events[-1]) // 1000 if st.events else 10**9
                self._json({"status": st.status, "rate": st.rate, "events_ms": ev, "quiet_ms": quiet,
                            "recording": st.session is not None})
            else:
                self._json({"error": "not found"}, 404)

        def do_POST(self):
            req = json.loads(self.rfile.read(int(self.headers.get("Content-Length", 0))) or b"{}")
            if self.path == "/session/start":
                if time.time() - st.last_rx > 1.5:
                    return self._json({"ok": False, "error": "no data from the board: is it plugged in?"})
                with st.lock:
                    st.session, st.marks = [], [(st.now_us(), "_gap")]
                return self._json({"ok": True})
            if self.path == "/mark":
                with st.lock:
                    st.marks.append((st.now_us(), str(req.get("label", "_gap"))))
                return self._json({"ok": True})
            if self.path == "/redo":  # throw away the current gesture's segment
                with st.lock:
                    for k in range(len(st.marks) - 1, -1, -1):
                        if not st.marks[k][1].startswith("_"):
                            st.marks[k] = (st.marks[k][0], "_redo")
                            break
                return self._json({"ok": True})
            if self.path == "/session/stop":
                return self._json(save_session(st))
            return self._json({"error": "not found"}, 404)

    return H


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--port", default=None, help="serial port (default: first /dev/cu.usbmodem*)")
    ap.add_argument("--http", type=int, default=8490)
    ap.add_argument("--fake", action="store_true", help="synthetic data, no board")
    a = ap.parse_args()
    st = Stream()
    if a.fake:
        threading.Thread(target=fake_reader, args=(st,), daemon=True).start()
    else:
        port = a.port or next(iter(sorted(glob.glob("/dev/cu.usbmodem*"))), None)
        if not port:
            sys.exit("no /dev/cu.usbmodem* port: plug the board in, or pass --port / --fake")
        threading.Thread(target=serial_reader, args=(st, port), daemon=True).start()

    def rate_loop():
        last = 0
        while True:
            time.sleep(1)
            st.rate, last = st.count - last, st.count

    threading.Thread(target=rate_loop, daemon=True).start()
    srv = ThreadingHTTPServer(("127.0.0.1", a.http), make_handler(st))
    print(f"recorder on http://127.0.0.1:{a.http}  ({'fake' if a.fake else 'board'})")
    srv.serve_forever()


if __name__ == "__main__":
    main()
