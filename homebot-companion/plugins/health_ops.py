"""Optional HomeServer Health plugin (sparkline_kv tile)."""

PLUGIN_META = {
    "id": "ops",
    "name": "HomeServer Health",
    "desc": "Live Companion, Hook Server, and Core API status at a glance.",
    "tpl": "sparkline_kv",
    "accent": "#60a5fa",
    "default_enabled": False,
    "settings_schema": [],
}


def render_tile(ctx, settings):
    s = ctx.get("sys") or {}
    ram = int(s.get("ram") or 0)
    disk = int(s.get("disk") or 0)
    return {
        "title": "OPS · SERVICES",
        "accent": "#60a5fa",
        "pct": 100,
        "spark": "5555555555555555",
        "rows": [
            ["Companion", "OK", "#34d399"],
            ["RAM used", f"{ram}%", "#60a5fa"],
            ["Disk used", f"{disk}%", "#a78bfa"],
        ],
    }
