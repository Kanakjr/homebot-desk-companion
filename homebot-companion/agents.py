"""Claude Code agent session registry & 5h usage estimator (stdlib only).

Standing rule: NEVER approve or answer Claude Code tool calls from the board.
The only allowed action is `focus_session`, which brings the owning terminal/IDE forward.
"""
import glob
import json
import os
import subprocess
import time

SESSION_TTL_S = 7200       # expire stale sessions after 2 h
ACTIVE_WINDOW_S = 120      # session counts as active for Crew rule if updated < 2 min ago
DONE_FADE_S = 600          # hide completed sessions after 10 min
MAX_SESSIONS = 4


class AgentRegistry:
    def __init__(self, claude_dir="~/.claude", gemini_dir="~/.gemini"):
        self.claude_dir = os.path.expanduser(claude_dir)
        self.gemini_dir = os.path.expanduser(gemini_dir)
        self.sessions = {}  # session_id -> dict
        self._usage_cache = None
        self._usage_at = 0.0
        self._gem_cache = None
        self._gem_at = 0.0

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
        prev_state = cur["state"]
        cur["updated"] = now

        pop_event = None
        if ev in ("SessionStart", "UserPromptSubmit"):
            cur["state"] = "working"
            cur["task"] = f"{cur['repo']} working"
            cur["step"] = "Thinking"
        elif ev == "PreToolUse":
            tool = str(payload.get("tool_name") or "tool")[:20]
            ti = payload.get("tool_input") if isinstance(payload.get("tool_input"), dict) else {}
            detail = ""
            if tool in ("Edit", "Write", "Read") and ti.get("file_path"):
                detail = " " + os.path.basename(str(ti["file_path"]))
            elif tool == "Bash" and ti.get("command"):
                detail = " " + str(ti["command"]).strip().split()[0]
            cur["state"] = "working"
            cur["step"] = (tool + detail)[:40]
        elif ev == "Notification":
            msg = str(payload.get("message") or f"{cur['repo']} needs input")[:60]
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
            cur["step"] = "Finished"
            if prev_state in ("working", "waiting"):
                pop_event = {
                    "t": "event",
                    "kind": "agent_done",
                    "text": f"{cur['repo']} finished",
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

    def estimate_usage(self, now=None):
        """Lightweight 5h token block estimate from ~/.claude/projects/**/*.jsonl (cached 60s)."""
        now = time.time() if now is None else now
        if self._usage_cache is not None and (now - self._usage_at) < 60:
            return self._usage_cache
        self._usage_at = now
        cutoff = now - 5 * 3600
        pattern = os.path.join(self.claude_dir, "projects", "**", "*.jsonl")
        total_tokens = 0
        earliest = None
        for path in glob.glob(pattern, recursive=True):
            try:
                if os.path.getmtime(path) < cutoff:
                    continue
                with open(path, "r", encoding="utf-8", errors="ignore") as f:
                    for line in f:
                        if '"usage"' not in line:
                            continue
                        obj = json.loads(line)
                        u = (obj.get("message") or {}).get("usage")
                        if not isinstance(u, dict):
                            continue
                        ts = obj.get("timestamp")
                        total_tokens += int(u.get("input_tokens") or 0) + int(u.get("output_tokens") or 0)
                        if ts and earliest is None:
                            earliest = os.path.getmtime(path)
            except (OSError, ValueError):
                continue
        if total_tokens <= 0:
            self._usage_cache = None
            return None
        # Conservative heuristic reference block (500k tokens = 100%)
        pct = int(min(100, round(total_tokens * 100 / 500_000)))
        resets_in = int(max(1, round(((earliest or cutoff) + 5 * 3600 - now) / 60)))
        self._usage_cache = {"pct": pct, "resets_in_min": resets_in}
        return self._usage_cache

    def estimate_gemini_usage(self, now=None):
        """Lightweight 5h Gemini/Antigravity activity estimate from local transcripts (cached 60s)."""
        now = time.time() if now is None else now
        if self._gem_cache is not None and (now - self._gem_at) < 60:
            return self._gem_cache
        self._gem_at = now
        cutoff = now - 5 * 3600
        pattern = os.path.join(self.gemini_dir, "antigravity", "brain", "*", ".system_generated", "logs", "transcript.jsonl")
        total_lines = 0
        for path in glob.glob(pattern):
            try:
                if os.path.getmtime(path) < cutoff:
                    continue
                with open(path, "rb") as f:
                    total_lines += sum(1 for _ in f)
            except OSError:
                continue
        if total_lines <= 0:
            self._gem_cache = None
            return None
        # Conservative heuristic: 400 transcript steps / 5h window = 100%
        pct = int(min(100, round(total_lines * 100 / 400)))
        self._gem_cache = {"pct": pct}
        return self._gem_cache

    def to_message(self, now=None):
        now = time.time() if now is None else now
        self.prune(now)
        ordered = sorted(self.sessions.values(), key=lambda s: s["updated"], reverse=True)[:MAX_SESSIONS]
        msg = {
            "t": "agents",
            "sessions": [
                {
                    "id": s["id"],
                    "repo": s["repo"],
                    "provider": s.get("provider", "claude"),
                    "task": s["task"],
                    "step": s["step"],
                    "state": s["state"],
                    "since": s["since"],
                }
                for s in ordered
            ],
        }
        usage = self.estimate_usage(now)
        if usage:
            msg["usage"] = usage
        gem = self.estimate_gemini_usage(now)
        if gem:
            msg["gemini_usage"] = gem
        return msg

    def focus_session(self, session_id):
        """Bring the terminal/IDE owning the session to front. Never approves prompts."""
        s = self.sessions.get(session_id)
        if not s:
            return False
        for app in ("Cursor", "Visual Studio Code", "iTerm2", "Terminal", "Claude"):
            try:
                r = subprocess.run(["pgrep", "-x", app], capture_output=True, timeout=1)
                if r.returncode == 0:
                    subprocess.run(["open", "-a", app], capture_output=True, timeout=2)
                    return True
            except (OSError, subprocess.SubprocessError):
                continue
        return False
