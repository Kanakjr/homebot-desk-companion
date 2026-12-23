"""Claude Code agent sessions: what runs, what it did, and today's totals (stdlib only).

Standing rule: NEVER approve or answer Claude Code tool calls from the board.
The only allowed action is `focus_session`, which brings the owning terminal/IDE forward.
"""
import glob
import json
import os
import re
import subprocess
import time

from agent_day import AgentDay, fmt_mins
from agent_text import plain, redact, summarize

# A macOS bundle id (com.googlecode.iterm2, com.apple.Terminal, ...): passed to `open -b` as one argv item.
BUNDLE_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9.\-]{2,79}$")

SESSION_TTL_S = 7200       # expire stale sessions after 2 h
ACTIVE_WINDOW_S = 120      # session counts as active for Crew rule if updated < 2 min ago
DONE_FADE_S = 3600         # a finished session keeps its result for an hour
MAX_SESSIONS = 4
NOT_WAITING = ("auth_success", "elicitation_complete", "elicitation_response", "agent_completed")
MSG_MAX = 1400             # the board's line buffer is 1536 bytes (LINE_MAX in companion.cpp)
LIMIT_FRESH_S = 1800       # a status-line figure older than this is unknown, not "still 42%"
EDIT_TOOLS = ("Edit", "Write", "MultiEdit", "NotebookEdit")


class AgentRegistry:
    def __init__(self, claude_dir="~/.claude", gemini_dir="~/.gemini", day_path=None):
        self.claude_dir = os.path.expanduser(claude_dir)
        self.gemini_dir = os.path.expanduser(gemini_dir)
        self.sessions = {}  # session_id -> dict
        self.limits = {}    # five_hour / seven_day -> {pct, resets_at, until}
        self.day = AgentDay(day_path)

    def on_hook(self, payload, now=None):
        """Ingest a Claude Code hook JSON payload. Returns optional pop-in event dict."""
        now = time.time() if now is None else now
        sid = str(payload.get("session_id") or "")[:40]
        if not sid:
            return None
        ev = str(payload.get("hook_event_name") or "")
        cwd = str(payload.get("cwd") or "")
        repo = os.path.basename(cwd.rstrip("/"))[:24] if cwd else "claude"
        prov_raw = str(payload.get("provider") or "").lower()
        provider = "gemini" if (prov_raw == "gemini" or "gemini" in sid.lower()) else "claude"

        if ev == "SessionEnd":
            self.sessions.pop(sid, None)
            return None

        cur = self.sessions.get(sid) or {
            "id": sid,
            "repo": repo,
            "cwd": cwd,
            "provider": provider,
            "task": f"{repo} working",
            "step": "Starting",
            "state": "working",
            "since": int(now),
            "updated": now,
        }
        cur["provider"] = provider
        if repo:
            cur["repo"] = repo
        if cwd:
            cur["cwd"] = cwd
        bundle = str(payload.get("_term_bundle") or "")
        if BUNDLE_RE.match(bundle):
            cur["bundle"] = bundle
        prev_state = cur["state"]
        prev_updated = cur["updated"]
        cur["updated"] = now

        pop_event = None
        if ev == "PreToolUse" and not cur.get("run_at"):  # woken by a background task, or we just restarted
            cur["run_at"] = now
        if ev in ("SessionStart", "UserPromptSubmit"):
            cur["state"] = "working"
            cur["task"] = f"{cur['repo']} working"
            cur["step"] = "Thinking"
            cur.pop("result", None)
            cur.pop("bg", None)
            if ev == "UserPromptSubmit":
                cur["run_at"], cur["edited"], cur["edits"] = now, set(), 0
        elif ev == "PreToolUse":
            tool = str(payload.get("tool_name") or "tool")[:20]
            ti = payload.get("tool_input") if isinstance(payload.get("tool_input"), dict) else {}
            detail = ""
            if tool in ("Edit", "Write", "Read") and ti.get("file_path"):
                detail = " " + os.path.basename(str(ti["file_path"]))
            elif tool == "Bash" and ti.get("command"):
                detail = " " + str(ti["command"]).strip().split()[0]
            if tool in EDIT_TOOLS:
                path = str(ti.get("file_path") or ti.get("notebook_path") or "")
                cur.setdefault("edited", set()).add(path)
                cur["edits"] = len(cur["edited"])
            cur["state"] = "working"
            cur["step"] = redact(plain(tool + detail))[:39]
        elif ev == "Notification":
            kind = str(payload.get("notification_type") or "")
            if kind in NOT_WAITING or (kind == "idle_prompt" and prev_state == "done"):
                cur["updated"] = prev_updated  # "still idle" is not news: keep the result on screen
                self.sessions[sid] = cur
                return None
            msg = redact(plain(str(payload.get("message") or f"{cur['repo']} needs input")))[:60]
            cur["state"] = "waiting"
            cur["step"] = msg[:40]
            pop_event = {
                "t": "event",
                "kind": "agent_waiting",
                "text": msg,
                "mood": "surprised",
                "target": "crew",
                "id": sid,
            }
        elif ev == "Stop":
            cur["state"] = "done"
            bg = payload.get("background_tasks")
            cur["bg"] = len(bg) if isinstance(bg, list) else 0
            cur["step"] = "Finished"
            cur["result"] = summarize(payload.get("last_assistant_message"))
            took = ""
            if cur.get("run_at"):  # one run per prompt, however many times Stop fires for it
                cur["run_s"] = int(max(0, now - cur["run_at"]))
                self.day.add_run(cur.pop("run_at"), now, cur.get("edits", 0), cur.get("cwd", ""))
                took = f" \u00b7 {fmt_mins(max(1, round(cur['run_s'] / 60)))}"
            if prev_state in ("working", "waiting"):
                pop_event = {
                    "t": "event",
                    "kind": "agent_done",
                    "text": f"{cur['repo']} finished{took}",
                    "mood": "happy",
                    "target": "crew",
                    "id": sid,
                }

        self.sessions[sid] = cur
        self.prune(now)
        return pop_event

    def prune(self, now=None):
        now = time.time() if now is None else now
        drop = []
        for sid, s in self.sessions.items():
            age = now - s["updated"]
            if age > SESSION_TTL_S or (s["state"] == "done" and age > DONE_FADE_S):
                drop.append(sid)
        for sid in drop:
            self.sessions.pop(sid, None)

    def waiting_sessions(self, now=None):
        self.prune(now)
        return [s for s in self.sessions.values() if s["state"] == "waiting"]

    def has_active(self, now=None):
        now = time.time() if now is None else now
        self.prune(now)
        return any(
            s["state"] in ("working", "waiting") and (now - s["updated"]) <= ACTIVE_WINDOW_S
            for s in self.sessions.values()
        )

    # ---- plan limits: only real figures, never an estimate ----

    def set_limits(self, payload, now=None):
        """`rate_limits` as Claude Code hands it to a status line (bin/hb-statusline)."""
        now = time.time() if now is None else now
        if not isinstance(payload, dict):
            return False
        ok = False
        for key in ("five_hour", "seven_day"):
            w = payload.get(key)
            if not isinstance(w, dict):
                continue
            pct, reset = w.get("used_percentage"), w.get("resets_at")
            if isinstance(pct, (int, float)) and isinstance(reset, (int, float)) and reset > now:
                self.limits[key] = {"pct": int(min(100, max(0, round(pct)))), "resets_at": float(reset),
                                    "until": min(now + LIMIT_FRESH_S, float(reset))}
                ok = True
        return ok

    def scan_limit_hits(self, now=None):
        """A session that ran into a limit writes the real reset time to its transcript. Blocking I/O."""
        now = time.time() if now is None else now
        for path in glob.glob(os.path.join(self.claude_dir, "projects", "*", "*.jsonl")):
            try:
                if now - os.path.getmtime(path) > 900:
                    continue
                with open(path, "rb") as f:
                    f.seek(0, os.SEEK_END)
                    f.seek(max(0, f.tell() - 65536))
                    lines = f.read().splitlines()
            except OSError:
                continue
            for line in lines:
                if b'"apiErrorParams"' not in line or b'"rate_limit_info"' not in line:
                    continue
                try:
                    info = json.loads(line)["apiErrorParams"]["rate_limit_info"]
                    key, reset = info["rateLimitType"], float(info["resetsAt"])
                except (ValueError, KeyError, TypeError):
                    continue
                if info.get("status") == "rejected" and key in ("five_hour", "seven_day") and reset > now:
                    self.limits[key] = {"pct": 100, "resets_at": reset, "until": reset}

    def limits_message(self, now=None):
        now = time.time() if now is None else now
        out = {}
        for key, w in self.limits.items():
            if w["until"] > now:
                out[key] = {"pct": w["pct"], "reset_min": int(max(1, (w["resets_at"] - now) // 60))}
        return out

    def discover_gemini_sessions(self, now=None):
        """Read-only discovery of active Antigravity/Gemini sessions updated within 15 min."""
        now = time.time() if now is None else now
        cutoff = now - 900
        pattern = os.path.join(self.gemini_dir, "antigravity", "brain", "*", ".system_generated", "logs", "transcript.jsonl")
        found = []
        for path in glob.glob(pattern):
            try:
                mt = os.path.getmtime(path)
                if mt < cutoff or mt > now + 60:
                    continue
                conv_dir = os.path.dirname(os.path.dirname(os.path.dirname(path)))
                cid = os.path.basename(conv_dir)
                age_s = max(0, int(now - mt))
                step = "Active now" if age_s < 120 else f"Active {age_s // 60}m ago"
                found.append({
                    "id": f"gem-{cid[:12]}",
                    "repo": "antigravity",
                    "provider": "gemini",
                    "task": "Gemini session",
                    "step": step,
                    "state": "working",
                    "since": int(mt),
                    "updated": mt,
                })
            except OSError:
                continue
        return found

    def to_message(self, now=None):
        now = time.time() if now is None else now
        self.prune(now)
        merged = list(self.sessions.values()) + self.discover_gemini_sessions(now)
        # who needs you, then who is working, then who finished; newest first in each group
        rank = {"waiting": 0, "error": 0, "working": 1}
        ordered = sorted(merged, key=lambda s: (rank.get(s["state"], 2), -s["updated"]))[:MAX_SESSIONS]
        rows = []
        for s in ordered:
            row = {k: s[k] for k in ("id", "repo", "step", "state")}
            row["provider"] = s.get("provider", "claude")
            if s["state"] == "done":
                row["run_s"] = s.get("run_s", 0)
                row["ago_s"] = int(max(0, now - s["updated"]))
                if s.get("result"):
                    row["result"] = s["result"]
                if s.get("bg"):
                    row["bg"] = s["bg"]
            elif s.get("run_at"):
                row["run_s"] = int(max(0, now - s["run_at"]))
            if s.get("edits"):
                row["edits"] = s["edits"]
            rows.append(row)
        msg = {"t": "agents", "sessions": rows, "today": self.day.summary(now)}
        limits = self.limits_message(now)
        if limits:
            msg["limits"] = limits
        # The board drops a line over 1536 bytes whole: give up the oldest result texts first.
        for row in reversed(rows):
            if len(json.dumps(msg, separators=(",", ":"))) <= MSG_MAX:
                break
            row.pop("result", None)
        return msg

    def focus_session(self, session_id):
        """Bring the terminal/IDE owning the session to front. Never approves prompts."""
        s = self.sessions.get(session_id)
        if not s:
            return False
        bundle = s.get("bundle", "")
        if BUNDLE_RE.match(bundle):  # the app this session runs in (from the hook), when known
            try:
                r = subprocess.run(["open", "-b", bundle], capture_output=True, timeout=2)
                if r.returncode == 0:
                    return True
            except (OSError, subprocess.SubprocessError):
                pass
        for app in ("Cursor", "Visual Studio Code", "iTerm2", "Terminal", "Claude"):
            try:
                r = subprocess.run(["pgrep", "-x", app], capture_output=True, timeout=1)
                if r.returncode == 0:
                    subprocess.run(["open", "-a", app], capture_output=True, timeout=2)
                    return True
            except (OSError, subprocess.SubprocessError):
                continue
        return False
