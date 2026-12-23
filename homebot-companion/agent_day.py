"""Today's agent activity: runs, time, edits and commits. Counts only, never text (stdlib only)."""
import json
import os
import subprocess
import time


def _day(ts):
    return time.strftime("%Y-%m-%d", time.localtime(ts))


def _midnight(ts):
    t = time.localtime(ts)
    return time.mktime((t.tm_year, t.tm_mon, t.tm_mday, 0, 0, 0, 0, 0, -1))


class AgentDay:
    """One run = a prompt to the moment the agent stops. Survives a restart through `path`."""

    def __init__(self, path=None):
        self.path = path
        self.data = {"day": "", "runs": [], "edits": 0, "dirs": [], "recap": False}
        self.commits = None  # None until counted
        if path:
            try:
                with open(path, encoding="utf-8") as f:
                    d = json.load(f)
                if isinstance(d, dict) and isinstance(d.get("runs"), list):
                    self.data.update({k: d[k] for k in self.data if k in d})
            except (OSError, ValueError):
                pass

    def _roll(self, now):
        if self.data["day"] != _day(now):
            self.data = {"day": _day(now), "runs": [], "edits": 0, "dirs": [], "recap": False}
            self.commits = None

    def _save(self):
        if not self.path:
            return
        tmp = self.path + ".tmp"
        try:
            with open(tmp, "w", encoding="utf-8") as f:
                json.dump(self.data, f)
            os.replace(tmp, self.path)
        except OSError:
            pass

    def add_run(self, start, end, edits, cwd):
        self._roll(end)
        start = max(start, _midnight(end))  # a run over midnight counts from midnight
        self.data["runs"].append([int(start), int(max(start, end))])
        self.data["edits"] += int(edits)
        if cwd and cwd not in self.data["dirs"]:
            self.data["dirs"].append(cwd)
        self._save()

    def count_commits(self, now=None):
        """Commits made today in the repos agents worked in (blocking: call it off the event loop)."""
        now = time.time() if now is None else now
        self._roll(now)
        seen = set()
        for cwd in list(self.data["dirs"]):
            try:
                me = subprocess.run(["git", "-C", cwd, "config", "user.email"],
                                    capture_output=True, text=True, timeout=3).stdout.strip()
                cmd = ["git", "-C", cwd, "log", "--branches", "--no-merges", "--format=%H", f"--since={int(_midnight(now))}"]
                if me:
                    cmd += ["--fixed-strings", f"--author={me}"]
                r = subprocess.run(cmd, capture_output=True, text=True, timeout=5)
            except (OSError, subprocess.SubprocessError):
                continue
            if r.returncode == 0:
                seen.update(r.stdout.split())  # worktrees of one repo share hashes: counted once
        self.commits = len(seen)
        return self.commits

    def hours(self):
        """24 digits, one per hour: 0 = nothing, 1..4 = up to 15 / 30 / 45 / 60+ agent minutes."""
        secs = [0.0] * 24
        for start, end in self.data["runs"]:
            t = float(start)
            while t < end:
                step = min(end, (int(t) // 60 + 1) * 60)
                secs[time.localtime(t).tm_hour] += step - t
                t = step
        return "".join("0" if s <= 0 else str(min(4, int(s // 900) + 1)) for s in secs)

    def summary(self, now=None):
        now = time.time() if now is None else now
        self._roll(now)
        runs = self.data["runs"]
        out = {"runs": len(runs), "mins": int(round(sum(e - s for s, e in runs) / 60)),
               "edits": self.data["edits"], "hours": self.hours()}
        if self.commits is not None:
            out["commits"] = self.commits
        return out

    def recap_event(self, hour, now=None):
        """The once-a-day evening pop-in, or None. Not before `hour`, and only if agents ran today."""
        now = time.time() if now is None else now
        self._roll(now)
        if hour < 0 or self.data["recap"] or not self.data["runs"] or time.localtime(now).tm_hour < hour:
            return None
        self.data["recap"] = True
        self._save()
        s = self.summary(now)
        return {"t": "event", "kind": "recap", "mood": "happy", "target": "recap",
                "text": f"Today: {s['runs']} run{'' if s['runs'] == 1 else 's'}, {fmt_mins(s['mins'])}"}


def fmt_mins(m):
    return f"{m // 60}h {m % 60:02d}m" if m >= 60 else f"{m}m"
