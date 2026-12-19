#!/usr/bin/env python3
"""A stand-in cinema player for testing: plays a made-up film and obeys the board.

Connects to the companion as role "cinema", reports now-playing every 5 s and on every change,
and handles pause / resume / seek / setVolume / next / key (C = subtitles) like the real player does.

    python3 fake_player.py [--host 127.0.0.1] [--port 8345] [--title "..."] [--minutes 128] [--at 0]
                           [--for SECONDS]

The cinema token comes from COMPANION_CINEMA_TOKEN in .env next to this file (or the env).
"""
import argparse
import asyncio
import json
import os
import time

from companion import load_env


async def run(a):
    env = load_env(os.environ.get("COMPANION_ENV", os.path.join(os.path.dirname(os.path.abspath(__file__)), ".env")))
    token = os.environ.get("COMPANION_CINEMA_TOKEN", env.get("COMPANION_CINEMA_TOKEN", ""))
    reader, writer = await asyncio.open_connection(a.host, a.port)
    send = lambda m: writer.write((json.dumps(m) + "\n").encode())
    send({"t": "hello", "role": "cinema", "token": token})
    st = {"pos": a.at * 60.0, "playing": True, "vol": 80, "at": time.monotonic(), "ep": 1}
    dur = a.minutes * 60.0
    # skip markers like the real player's "skip" plugin: --intro 60:90 [--recap 5:40]
    seg = []
    for typ, spec in (("recap", a.recap), ("intro", a.intro)):
        if spec:
            s0, s1 = (float(x) for x in spec.split(":"))
            seg.append({"type": typ, "start": s0, "end": s1})
    st["subs"] = False

    def pos():
        p = st["pos"] + (time.monotonic() - st["at"] if st["playing"] else 0)
        return min(p, dur)

    def report():
        st["pos"], st["at"] = pos(), time.monotonic()
        title = a.title if not a.series else f"{a.title}"
        send({"t": "np", "title": title, "sub": f"S1 E{st['ep']}" if a.series else "2026",
              "kind": "episode" if a.series else "movie", "dur": dur, "pos": round(st["pos"], 1),
              "state": "playing" if st["playing"] else "paused", "vol": st["vol"], "target": "Fake player",
              "seg": seg})

    report()
    end = time.monotonic() + a.for_s if a.for_s else None

    async def reports():
        while True:
            await asyncio.sleep(5)
            report()
            await writer.drain()

    rep = asyncio.create_task(reports())
    try:
        while end is None or time.monotonic() < end:
            try:
                line = await asyncio.wait_for(reader.readline(), 1)
            except asyncio.TimeoutError:
                continue
            if not line:
                print("companion closed the connection")
                return
            m = json.loads(line)
            if m.get("t") == "ping":
                send({"t": "pong"})
                continue
            if m.get("t") != "cmd":
                continue
            act, p = m.get("action"), m.get("payload") or {}
            print("cmd", act, p, flush=True)
            st["pos"], st["at"] = pos(), time.monotonic()
            if act == "pause":
                st["playing"] = False
            elif act == "resume":
                st["playing"] = True
            elif act == "seek" and isinstance(p.get("timeMs"), (int, float)):
                st["pos"] = max(0, min(dur, p["timeMs"] / 1000))
            elif act == "setVolume" and isinstance(p.get("volume"), (int, float)):
                st["vol"] = int(p["volume"])
            elif act == "key" and str(p.get("key", "")).lower() == "c":
                st["subs"] = not st["subs"]
                print("subtitles", "on" if st["subs"] else "off", flush=True)
            elif act == "next":
                st["ep"] += 1
                st["pos"] = 0
            report()
            await writer.drain()
        send({"t": "np", "state": "idle"})
        await writer.drain()
    finally:
        rep.cancel()
        writer.close()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=8345)
    ap.add_argument("--title", default="The Long Night Shift")
    ap.add_argument("--minutes", type=float, default=128)
    ap.add_argument("--at", type=float, default=0, help="start position in minutes")
    ap.add_argument("--series", action="store_true")
    ap.add_argument("--intro", default="", help="intro marker START:END in seconds, e.g. 60:90")
    ap.add_argument("--recap", default="", help="recap marker START:END in seconds")
    ap.add_argument("--for", dest="for_s", type=float, default=0, help="stop after this many seconds (0 = run)")
    asyncio.run(run(ap.parse_args()))


if __name__ == "__main__":
    main()
