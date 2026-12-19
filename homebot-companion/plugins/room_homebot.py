"""Optional HomeBot Room plugin (quad_arcs tile), information only.

The board no longer runs scenes (WORK / MOVIE / SLEEP / AIR were retired: devices are driven
directly from the Home controls stack). The four arcs now label what the centre shows, and the
lit arc points at whatever needs attention: AIR when PM2.5 is poor, TEMP when it is hot.
"""

PLUGIN_META = {
    "id": "room",
    "name": "Room",
    "desc": "Temperature, humidity and air quality from HomeBot (read-only).",
    "tpl": "quad_arcs",
    "accent": "#f2994a",
    "default_enabled": True,
    "settings_schema": [],
}


def render_tile(ctx, settings):
    room = ctx.get("room") or {}
    active = 0
    pm = room.get("pm25")
    temp = room.get("temp")
    if isinstance(pm, (int, float)) and pm > 35:
        active = 2
    elif isinstance(temp, (int, float)) and temp >= 30:
        active = 0
    else:
        active = 3
    return {
        "title": "ROOM",
        "accent": "#f2994a",
        "labels": ["TEMP", "HUMIDITY", "AIR", "HOME"],
        "colors": ["#f59e0b", "#5fd4e6", "#34d399", "#f2994a"],
        "active": active,
    }
