"""Safe Mac-only Macro Remote plugin (button_ring tile, stdlib only)."""
import subprocess

PLUGIN_META = {
    "id": "macros",
    "name": "Mac Macro Remote",
    "desc": "One-thumb Mac controls: LOCK, AWAKE (caffeinate), MUTE, DND, SLEEP.",
    "tpl": "button_ring",
    "accent": "#5fd4e6",
    "default_enabled": True,
    "settings_schema": [],
}

_CAFFEINE = {"proc": None}


def render_tile(ctx, settings):
    awake_on = _CAFFEINE["proc"] is not None and _CAFFEINE["proc"].poll() is None
    return {
        "title": "MAC MACROS",
        "accent": "#5fd4e6",
        "buttons": [
            ["LOCK", "lock", "#ef4444"],
            ["AWAKE" if not awake_on else "ON!", "awake", "#34d399"],
            ["MUTE", "mute", "#f59e0b"],
            ["DISP", "display_sleep", "#818cf8"],
            ["PING", "ping", "#5fd4e6"],
        ],
    }


def on_action(action_id, ctx, settings):
    try:
        if action_id == "lock":
            subprocess.Popen(["pmset", "displaysleepnow"])
            return True, "Display locked"
        if action_id == "display_sleep":
            subprocess.Popen(["pmset", "displaysleepnow"])
            return True, "Display asleep"
        if action_id == "awake":
            p = _CAFFEINE["proc"]
            if p is not None and p.poll() is None:
                p.terminate()
                _CAFFEINE["proc"] = None
                return True, "Caffeinate off"
            _CAFFEINE["proc"] = subprocess.Popen(["caffeinate", "-d"])
            return True, "Staying awake"
        if action_id == "mute":
            subprocess.run(
                ["osascript", "-e", "set volume output muted not (output muted of (get volume settings))"],
                timeout=3,
            )
            return True, "Toggled mute"
        if action_id == "ping":
            return True, "Mac connected"
    except (OSError, subprocess.SubprocessError) as e:
        return False, str(e)[:32]
    return False, "Unknown macro"
