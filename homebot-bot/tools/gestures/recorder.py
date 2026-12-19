#!/usr/bin/env python3
"""Record labelled IMU takes from the board, for designing tap / knock / flick gestures.

  uv run --with pyserial tools/gestures/recorder.py            # board on the first /dev/cu.usbmodem*
  python3 tools/gestures/recorder.py --fake                    # no board: synthetic taps (to try the tool)

Open http://127.0.0.1:8490 : a live plot of the accelerometer and gyro, a list of gestures, and a Record
button. Pick a gesture, press Record, do it 5 times about a second apart. Each take is saved as
build/gestures/<label>/<time>.csv (t_us, ax, ay, az, gx, gy, gz in g and deg/s). Record the "noise"
labels too (typing, mouse, a bump on the desk): a gesture is only useful if those never look like it.
Then: python3 tools/gestures/analyze.py

The board side is src/imu_stream.cpp: "imu on" starts ~500 Hz raw lines "I,t_us,ax,ay,az,gx,gy,gz".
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
LABELS = [
    ("tap-right", "Tap the right side of the case"),
    ("tap-left", "Tap the left side"),
    ("tap-top", "Tap the top edge"),
    ("tap-bottom", "Tap the bottom edge"),
    ("knock-back", "Knock on the back / the monitor behind it"),
    ("double-tap-right", "Two quick taps on the right side"),
    ("flick-up", "Flick the board up (if not mounted)"),
    ("noise-typing", "Just type normally for the take"),
    ("noise-mouse", "Use the mouse / trackpad normally"),
    ("noise-desk", "Bump the desk, put a mug down"),
    ("noise-screen-tap", "Tap the touch screen normally"),
]

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
OUT = os.path.join(ROOT, "build", "gestures")


class Stream:
    """Latest samples (ring) plus an optional capture list."""

    def __init__(self):
        self.lock = threading.Lock()
        self.ring = collections.deque(maxlen=500 * 6)  # 6 s
        self.capture = None
        self.rate = 0.0
        self.count = 0
        self.last_rx = 0.0
        self.status = "starting"

    def add(self, s):
        with self.lock:
            self.ring.append(s)
            self.count += 1
            self.last_rx = time.time()
            if self.capture is not None:
                self.capture.append(s)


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
    """Synthetic 500 Hz stream: gravity on -z, sensor noise, and a tap-like burst every ~1.3 s."""
    st.status = "fake board"
    t0 = time.time()
    k = 0
    next_tap = 1.0
    axis_cycle = [(0, 1), (0, -1), (1, 1), (1, -1), (2, 1)]
    a_i = 0
    while True:
        now = time.time() - t0
        while k / 500 < now:
            tt = k / 500
            ax, ay, az = random.gauss(0, 0.004), random.gauss(0, 0.004), -1 + random.gauss(0, 0.004)
            gx, gy, gz = (random.gauss(0, 0.3) for _ in range(3))
            dt = tt - next_tap
            if 0 <= dt < 0.06:
                axis, sign = axis_cycle[a_i % 5]
                amp = 1.6 * math.exp(-dt / 0.008) * math.cos(2 * math.pi * 90 * dt) * sign
                if axis == 0:
                    ax += amp; gy += 60 * amp
                elif axis == 1:
                    ay += amp; gx -= 60 * amp
                else:
                    az += amp
            elif dt >= 0.06:
                next_tap += 1.3
                a_i += 1
            st.add((int(tt * 1e6), ax, ay, az, gx, gy, gz))
            k += 1
        time.sleep(0.01)


PAGE = r"""<!doctype html><html><head><meta charset=utf-8><title>Gesture recorder</title>
<meta name=viewport content="width=device-width,initial-scale=1"><style>
body{margin:0;background:#0b0a10;color:#ece8e3;font:15px system-ui;display:grid;grid-template-columns:300px 1fr;height:100vh}
aside{padding:18px;border-right:1px solid #2a2633;overflow:auto}main{padding:18px;display:flex;flex-direction:column;gap:12px}
h1{font-size:18px;margin:0 0 4px}.muted{color:#8a847e;font-size:13px}
label{display:block;padding:8px 10px;border-radius:10px;margin:4px 0;cursor:pointer;background:#14121a}
label:has(input:checked){outline:2px solid #f5b971}label input{margin-right:8px}label small{display:block;color:#8a847e;margin-left:24px}
.n{float:right;color:#f5b971;font-weight:700}
button{padding:14px;border:0;border-radius:12px;background:#f5b971;color:#1a1208;font:700 16px system-ui;cursor:pointer;width:100%;margin-top:10px}
button:disabled{opacity:.5}canvas{width:100%;flex:1;background:#0f0d14;border-radius:14px}
#msg{font-size:20px;font-weight:700;min-height:28px;color:#f5b971}.legend span{margin-right:14px}
</style></head><body><aside><h1>Gesture recorder</h1><div class=muted id=st>...</div>
<div id=labels></div><div class=muted style="margin-top:8px">Take length <input id=secs type=number value=7 min=2 max=30 style="width:50px"> s</div>
<button id=rec>Record take</button><div class=muted style="margin-top:10px">Do the gesture 5 times about 1 s apart. Hold still before and after.</div></aside>
<main><div id=msg></div><div class="legend muted"><span style=color:#ff6b6b>ax</span><span style=color:#5fd4e6>ay</span><span style=color:#a3e635>az</span>
<span style=color:#f5b971>|jerk|</span><span style=color:#c084fc>|gyro|/200</span></div><canvas id=c></canvas><div class=muted id=last></div></main>
<script>
const L=__LABELS__;let counts={};
function drawLabels(){document.getElementById('labels').innerHTML=L.map((l,i)=>`<label><input type=radio name=l value="${l[0]}" ${i?'':'checked'}>${l[0]}<span class=n>${counts[l[0]]||0}</span><small>${l[1]}</small></label>`).join('')}
async function refresh(){const r=await (await fetch('/info')).json();counts=r.counts;const sel=document.querySelector('input[name=l]:checked')?.value;drawLabels();
if(sel)document.querySelector(`input[value="${sel}"]`).checked=true;document.getElementById('st').textContent=r.status+' · '+r.rate.toFixed(0)+' Hz'}
drawLabels();refresh();setInterval(refresh,3000);
const cv=document.getElementById('c'),cx=cv.getContext('2d');
async function plot(){const r=await (await fetch('/recent')).json();const W=cv.width=cv.clientWidth*devicePixelRatio,H=cv.height=cv.clientHeight*devicePixelRatio;
cx.clearRect(0,0,W,H);const n=r.length;if(n<2)return;const sx=W/(n-1);
function line(f,col,sc,off){cx.strokeStyle=col;cx.lineWidth=1.5*devicePixelRatio;cx.beginPath();r.forEach((s,i)=>{const y=H*off-f(s,i)*sc*H;i?cx.lineTo(i*sx,y):cx.moveTo(0,y)});cx.stroke()}
line(s=>s[1],'#ff6b6b',.12,.3);line(s=>s[2],'#5fd4e6',.12,.3);line(s=>s[3]+1,'#a3e635',.12,.3);
line((s,i)=>i?Math.hypot(s[1]-r[i-1][1],s[2]-r[i-1][2],s[3]-r[i-1][3]):0,'#f5b971',.25,.75);
line(s=>Math.hypot(s[4],s[5],s[6])/200,'#c084fc',.25,.95)}
setInterval(plot,120);
document.getElementById('rec').onclick=async()=>{const b=document.getElementById('rec'),m=document.getElementById('msg');
const label=document.querySelector('input[name=l]:checked').value,secs=+document.getElementById('secs').value;b.disabled=true;
for(let k=3;k>0;k--){m.textContent='Get ready… '+k;await new Promise(r=>setTimeout(r,700))}
m.textContent='GO: '+label+' ×5';const r=await (await fetch('/take',{method:'POST',body:JSON.stringify({label,secs})})).json();
m.textContent=r.ok?`Saved ${r.samples} samples, ${r.events} events seen`:'Failed: '+r.error;document.getElementById('last').textContent=r.file||'';b.disabled=false;refresh()};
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
            if self.path == "/":
                b = PAGE.replace("__LABELS__", json.dumps(LABELS)).encode()
                self.send_response(200)
                self.send_header("Content-Type", "text/html")
                self.end_headers()
                self.wfile.write(b)
            elif self.path == "/recent":
                with st.lock:
                    r = list(st.ring)[-1000:]  # last 2 s
                self._json([[s[0], *[round(x, 4) for x in s[1:]]] for s in r[::2]])
            elif self.path == "/info":
                counts = {lab: len(glob.glob(os.path.join(OUT, lab, "*.csv"))) for lab, _ in LABELS}
                self._json({"status": st.status, "rate": st.rate, "counts": counts})
            else:
                self._json({"error": "not found"}, 404)

        def do_POST(self):
            if self.path != "/take":
                return self._json({"error": "not found"}, 404)
            req = json.loads(self.rfile.read(int(self.headers.get("Content-Length", 0))) or b"{}")
            label = str(req.get("label", ""))
            if label not in dict(LABELS):
                return self._json({"ok": False, "error": "unknown label"})
            secs = max(2, min(30, float(req.get("secs", 7))))
            with st.lock:
                st.capture = []
            time.sleep(secs)
            with st.lock:
                cap, st.capture = st.capture, None
            if len(cap) < secs * 100:
                return self._json({"ok": False, "error": f"only {len(cap)} samples: is the board streaming?"})
            os.makedirs(os.path.join(OUT, label), exist_ok=True)
            path = os.path.join(OUT, label, time.strftime("%Y%m%d-%H%M%S") + ".csv")
            with open(path, "w") as f:
                f.write("t_us,ax,ay,az,gx,gy,gz\n")
                for s in cap:
                    f.write("%d,%.5f,%.5f,%.5f,%.3f,%.3f,%.3f\n" % s)
            sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
            from analyze import detect_events  # noqa: E402
            ev = detect_events(cap)
            return self._json({"ok": True, "samples": len(cap), "events": len(ev), "file": os.path.relpath(path, ROOT)})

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
    print(f"recorder on http://127.0.0.1:{a.http}  ({'fake' if a.fake else 'board'}), takes -> {OUT}")
    srv.serve_forever()


if __name__ == "__main__":
    main()
