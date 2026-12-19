"""Mac mini live context signals (front app, idle time, Spotify) — stdlib only."""
import re
import subprocess


def _run(*cmd, timeout=2.0):
    try:
        return subprocess.run(cmd, capture_output=True, text=True, timeout=timeout).stdout.strip()
    except (OSError, subprocess.SubprocessError):
        return ""


def front_app():
    """Return the frontmost macOS application name (e.g. 'Cursor', 'Spotify', 'Xcode')."""
    out = _run("lsappinfo", "info", "-only", "name", "front")
    m = re.search(r'"LSDisplayName"\s*=\s*"([^"]+)"', out)
    if m:
        return m.group(1)
    # Fallback via osascript (fast when System Events is running)
    out = _run("osascript", "-e", 'tell application "System Events" to get name of first process whose frontmost is true')
    return out or ""


def idle_seconds():
    """Return macOS HID idle time in seconds from IOHIDSystem."""
    out = _run("ioreg", "-c", "IOHIDSystem")
    m = re.search(r'"HIDIdleTime"\s*=\s*(\d+)', out)
    if not m:
        return 0
    return int(int(m.group(1)) / 1_000_000_000)


def spotify_state():
    """Return dict {state, title, artist, pos, dur, vol, art} if Spotify is already running, else None."""
    check = _run("pgrep", "-x", "Spotify")
    if not check:
        return None
    script = (
        'tell application "Spotify"\n'
        '  set st to player state as string\n'
        '  if st is not "playing" then return st\n'
        '  set tr to name of current track\n'
        '  set ar to artist of current track\n'
        '  set du to (duration of current track) / 1000\n'
        '  set po to player position\n'
        '  set vo to sound volume\n'
        '  set aw to ""\n'
        '  try\n'
        '    set aw to artwork url of current track\n'
        '  end try\n'
        '  return st & "||" & tr & "||" & ar & "||" & po & "||" & du & "||" & vo & "||" & aw\n'
        'end tell'
    )
    out = _run("osascript", "-e", script, timeout=2.0)
    if not out or "||" not in out:
        return None
    parts = out.split("||")
    if len(parts) < 6 or parts[0] != "playing":
        return None
    try:
        return {
            "state": "playing",
            "title": parts[1][:60],
            "artist": parts[2][:48],
            "pos": round(float(parts[3]), 1),
            "dur": round(float(parts[4]), 1),
            "vol": int(float(parts[5])),
            "art": parts[6].strip() if len(parts) > 6 else "",
        }
    except ValueError:
        return None


def sample_signals():
    """Poll all Mac context signals in one call (intended for asyncio.to_thread)."""
    app = front_app()
    idle = idle_seconds()
    sp = spotify_state()
    return {
        "front_app": app,
        "idle_s": idle,
        "spotify": sp,
    }
