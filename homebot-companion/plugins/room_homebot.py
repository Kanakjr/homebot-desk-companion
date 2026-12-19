"""Optional HomeBot Room plugin (quad_arcs tile)."""

PLUGIN_META = {
    "id": "room",
    "name": "Room Quadrants",
    "desc": "WORK, MOVIE, SLEEP, AIR pixel arcs with live HomeBot temp & air quality.",
    "tpl": "quad_arcs",
    "accent": "#f2994a",
    "default_enabled": True,
    "settings_schema": [],
}


def render_tile(ctx, settings):
    return {
        "title": "ROOM",
        "accent": "#f2994a",
        "labels": ["WORK", "MOVIE", "SLEEP", "AIR"],
        "colors": ["#f59e0b", "#f2994a", "#818cf8", "#5fd4e6"],
        "active": ctx.get("room_active", 1),
    }
