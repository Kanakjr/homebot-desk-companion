"""Optional Next Meeting Calendar plugin (metric_ring tile)."""

PLUGIN_META = {
    "id": "calendar",
    "name": "Next Meeting",
    "desc": "Countdown ring for your next calendar event on macOS.",
    "tpl": "metric_ring",
    "accent": "#f59e0b",
    "default_enabled": False,
    "settings_schema": [],
}


def render_tile(ctx, settings):
    return {
        "title": "CALENDAR",
        "accent": "#f59e0b",
        "pct": 0,
        "metric": "CLEAR",
        "sub": "No upcoming events",
    }
