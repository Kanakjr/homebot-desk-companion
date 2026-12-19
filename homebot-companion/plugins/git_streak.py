"""Git & GitHub Contribution Streak plugin (matrix_grid tile, stdlib only)."""
import datetime
import json
import os
import shutil
import subprocess
import time

PLUGIN_META = {
    "id": "git",
    "name": "Git & Build Streak",
    "desc": "GitHub pixel contribution heatmap, streak ring, and commits today (auto-detects gh CLI).",
    "tpl": "matrix_grid",
    "accent": "#39d353",
    "default_enabled": True,
    "settings_schema": [
        {"key": "github_user", "label": "GitHub Username (blank = auto)", "default": ""},
        {"key": "repo_path", "label": "Fallback Local Repo Path", "default": ""},
    ],
}

_CACHE = {"at": 0.0, "user": None, "data": None}
CACHE_TTL_S = 600


def _fetch_github(user):
    if not shutil.which("gh"):
        return None
    if not user:
        r = subprocess.run(["gh", "api", "user", "--jq", ".login"], capture_output=True, text=True, timeout=5)
        if r.returncode != 0 or not r.stdout.strip():
            return None
        user = r.stdout.strip()
    query = (
        'query($u:String!){user(login:$u){contributionsCollection{'
        'contributionCalendar{totalContributions weeks{contributionDays{date contributionCount}}}}}}'
    )
    r = subprocess.run(
        ["gh", "api", "graphql", "-f", f"query={query}", "-f", f"u={user}"],
        capture_output=True, text=True, timeout=8,
    )
    if r.returncode != 0:
        return None
    cal = json.loads(r.stdout)["data"]["user"]["contributionsCollection"]["contributionCalendar"]
    days = [d for w in cal["weeks"] for d in w["contributionDays"]]
    if not days:
        return None
    # Last 50 days -> 10x5 pixel matrix encoded as levels '0'..'4'
    last50 = days[-50:]
    max_c = max(1, max(d["contributionCount"] for d in last50))
    grid = ""
    for d in last50:
        cnt = d["contributionCount"]
        if cnt <= 0:
            lvl = 0
        else:
            lvl = min(4, 1 + int((cnt * 3.99) / max_c))
        grid += str(lvl)
    grid = grid.rjust(50, "0")

    # Compute current streak backwards from today (allow today == 0 if yesterday > 0)
    streak = 0
    for i, d in enumerate(reversed(days)):
        if d["contributionCount"] > 0:
            streak += 1
        elif i == 0:
            continue
        else:
            break
    today_cnt = days[-1]["contributionCount"]
    return {
        "user": user,
        "title": f"{streak}-DAY STREAK",
        "metric": f"{today_cnt} TODAY",
        "sub": f"{user} · {cal['totalContributions']} yr",
        "pct": min(100, streak * 7),
        "grid": grid,
    }


def _fetch_local(repo_path):
    if not repo_path or not os.path.isdir(repo_path):
        return None
    r = subprocess.run(
        ["git", "-C", repo_path, "log", "--since=50 days ago", "--format=%cs"],
        capture_output=True, text=True, timeout=5,
    )
    if r.returncode != 0:
        return None
    counts = {}
    for line in r.stdout.splitlines():
        counts[line.strip()] = counts.get(line.strip(), 0) + 1
    today = datetime.date.today()
    last50 = [counts.get((today - datetime.timedelta(days=49 - i)).isoformat(), 0) for i in range(50)]
    max_c = max(1, max(last50))
    grid = "".join("0" if c == 0 else str(min(4, 1 + int((c * 3.99) / max_c))) for c in last50)
    streak = 0
    for i, c in enumerate(reversed(last50)):
        if c > 0:
            streak += 1
        elif i == 0:
            continue
        else:
            break
    return {
        "title": f"{streak}-DAY STREAK",
        "metric": f"{last50[-1]} TODAY",
        "sub": os.path.basename(repo_path),
        "pct": min(100, streak * 7),
        "grid": grid,
    }


def render_tile(ctx, settings):
    user = str(settings.get("github_user") or "").strip()
    repo_path = os.path.expanduser(str(settings.get("repo_path") or "").strip())
    now = time.monotonic()
    if _CACHE["data"] and _CACHE["user"] == user and (now - _CACHE["at"]) < CACHE_TTL_S:
        return dict(_CACHE["data"])
    data = None
    try:
        data = _fetch_github(user)
    except (OSError, ValueError, KeyError, subprocess.SubprocessError):
        data = None
    if not data:
        try:
            data = _fetch_local(repo_path)
        except (OSError, ValueError, subprocess.SubprocessError):
            data = None
    if not data:
        data = {
            "title": "GIT STREAK",
            "metric": "--",
            "sub": "Set github_user in Store",
            "pct": 0,
            "grid": "0" * 50,
        }
    _CACHE["at"] = now
    _CACHE["user"] = user
    _CACHE["data"] = data
    return dict(data)
