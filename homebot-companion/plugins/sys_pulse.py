"""Live System Pulse & Top Apps plugin (sparkline_kv tile, stdlib only)."""
from collections import deque

PLUGIN_META = {
    "id": "pulse",
    "name": "Live System Pulse",
    "desc": "Scrolling CPU pixel sparkline, live MB/s network speed, and top 3 Mac apps.",
    "tpl": "sparkline_kv",
    "accent": "#34d399",
    "default_enabled": True,
    "settings_schema": [
        {"key": "cpu_alert_pct", "label": "CPU Alert %", "default": 92},
    ],
}

_HISTORY = deque([10, 12, 14, 12, 16, 15, 13, 15, 18, 16, 14, 15, 17, 15, 14, 15], maxlen=16)


def render_tile(ctx, settings):
    s = ctx.get("sys") or {}
    cpu = int(s.get("cpu") or 0)
    _HISTORY.append(max(0, min(100, cpu)))
    alert_pct = int(settings.get("cpu_alert_pct") or 92)
    accent = "#ef4444" if cpu >= alert_pct else "#34d399"
    net = float(s.get("net_down") or 0.0) + float(s.get("net_up") or 0.0)

    # Encode 16 sparkline values as 0..6 height digits for compact JSON
    spark = "".join(str(max(1, min(6, (v + 16) // 17))) for v in _HISTORY)
    rows = []
    top_cpu = s.get("top_cpu") or []
    top_ram = s.get("top_ram") or []
    if top_cpu:
        name, val = top_cpu[0]
        rows.append([str(name)[:14], f"{val:.1f}%", "#34d399"])
    for entry in top_ram[:2]:
        name, val = entry
        col = "#60a5fa" if len(rows) == 1 else "#a78bfa"
        rows.append([str(name)[:14], f"{val:.1f}G", col])

    return {
        "title": f"PULSE · {net:.1f} MB/s",
        "accent": accent,
        "pct": cpu,
        "spark": spark,
        "rows": rows[:3],
    }
