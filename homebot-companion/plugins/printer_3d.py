"""Optional 3D Printer Live plugin (metric_ring tile)."""

PLUGIN_META = {
    "id": "printer",
    "name": "3D Printer Live",
    "desc": "Progress ring, time remaining, bed & nozzle temps (requires HomeBot core).",
    "tpl": "metric_ring",
    "accent": "#38bdf8",
    "default_enabled": False,
    "settings_schema": [],
}


def render_tile(ctx, settings):
    return {
        "title": "3D PRINTER",
        "accent": "#38bdf8",
        "pct": 0,
        "metric": "IDLE",
        "sub": "No active print",
    }
