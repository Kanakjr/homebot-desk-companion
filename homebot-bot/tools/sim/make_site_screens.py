#!/usr/bin/env python3
"""Render the GitHub Pages screenshots from the live emulator in demo mode (what a fresh board shows).

Usage (from homebot-bot/tools/sim): python3 make_site_screens.py ../../../site/screens
Starts a private offline emulator, drives it, writes round PNGs, stops it.
"""
import os
import subprocess
import sys
import time
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ux_run import Emu, CTL, frame_image  # noqa: E402

PORT = 8483


def main():
    out = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "site-screens")
    os.makedirs(out, exist_ok=True)
    here = os.path.dirname(os.path.abspath(__file__))
    proc = subprocess.Popen([sys.executable, os.path.join(here, "live.py"), "--port", str(PORT)],
                            stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
    url = f"http://127.0.0.1:{PORT}"
    try:
        for _ in range(600):
            try:
                urllib.request.urlopen(url + "/info", timeout=1)
                break
            except OSError:
                time.sleep(0.5)
        e = Emu(url, out)
        e.cmd("scenario demo")
        e.cmd("demo_tick 10000")
        e.home(); e.cmd("ff 1500")
        e.shot("home", "the cat")
        e.cmd("demo_tick 70000"); e.cmd("ff 46000")  # let the 45 s pop-in go: the pill stays
        for _ in range(6):  # catch the pulse at full brightness
            e.cmd("ff 250")
            px = frame_image(e)
            if px.getpixel((150, 343))[0] > 235:
                break
        e.shot("needs-you", "an agent needs you")
        e.cmd("demo_tick 10000")
        e.cmd("goto 2"); e.cmd("ff 1500")
        e.shot("music", "music")
        e.home(); e.cmd(f"goto {CTL}"); e.cmd("tile 0"); e.cmd("ff 1500")
        e.shot("light", "a light")
        e.cmd("tile 3"); e.cmd("ff 1500")
        e.shot("plugs", "plugs")
        e.cmd("goto 1"); e.cmd("ff 1500")
        e.shot("colour", "colour")
        e.home(); e.fixture("movie_play_intro"); e.cmd("ff 2500")
        e.shot("cinema", "cinema")
        e.fixture("movie_stop"); e.cmd("ff 500")
        e.cmd("goto 5"); e.cmd("ff 1500")
        e.shot("crew", "agents")
        e.cmd("demo_tick 110000"); e.cmd("ff 8000"); e.home(); e.cmd("goto 5"); e.cmd("ff 300"); e.cmd("tap 233 151"); e.cmd("ff 500")
        e.shot("agent-result", "what a finished agent did")
        e.home(); e.cmd("setup_screen show")
        e.shot("setup", "setup")
        e.cmd("setup_screen hide")
    finally:
        proc.terminate()
    print("screens in", out)


if __name__ == "__main__":
    main()
