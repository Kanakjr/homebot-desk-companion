"""Context Engine for HomeBot UI v2 (DESIGN.md §3).

Pure priority rules engine with 5 s anti-flicker hold, board lock override,
and rate-limited pop-in event triggers for the Stepped Chonk Cat mascot.
"""
import time

HOLD_S = 5.0
EVENT_COOLDOWN_S = 120.0
CODING_APPS = {
    "xcode", "code", "visual studio code", "cursor", "terminal",
    "iterm2", "iterm", "ghostty", "zed", "warp", "windsurf",
}

ACCENTS = {
    "orbit": "#e07a5f",
    "crew": "#ffd166",
    "build": "#b79cff",
    "film": "#f2994a",
    "music": "#5fd4e6",
    "night": "#5a4c6e",
    "room": "#f2994a",
}


class ContextEngine:
    def __init__(self):
        self.current_face = "orbit"
        self.pending_face = None
        self.pending_since = 0.0
        self.locked_face = None
        self.build_state = None  # {project, pct, started, tests, active}
        self._last_event_at = 0.0
        self._hot_since = None

    def set_lock(self, face):
        self.locked_face = face if face else None

    def on_build(self, payload, now=None):
        """Ingest POST /build from hb-notify. Returns optional pop-in event dict."""
        now = time.monotonic() if now is None else now
        op = str(payload.get("op") or "")
        project = str(payload.get("project") or "build")[:24]
        if op == "start":
            self.build_state = {
                "project": project,
                "pct": int(payload.get("pct") or 5),
                "started": now,
                "tests": payload.get("tests"),
                "active": True,
            }
            return None
        if op == "progress":
            if not self.build_state:
                self.build_state = {"project": project, "started": now, "active": True}
            self.build_state["pct"] = int(max(0, min(100, payload.get("pct") or 0)))
            if payload.get("tests") is not None:
                self.build_state["tests"] = payload["tests"]
            return None
        if op in ("done", "fail"):
            self.build_state = None
            ok = op == "done"
            return {
                "t": "event",
                "kind": "build_done" if ok else "build_fail",
                "text": f"{project} {'build ok' if ok else 'build failed'}",
                "mood": "happy" if ok else "worried",
                "target": "orbit",
            }
        return None

    def _raw_pick(self, inputs, local_hour):
        """Return (face, app, line, progress, payload, pin, immediate)."""
        np = inputs.get("np") or {}
        if np.get("state") == "playing":
            return ("film", "CINEMA", np.get("title") or "Movie", -1.0, {}, False, True)

        if inputs.get("agent_waiting"):
            return ("crew", "CLAUDE", "Needs your input", -1.0, {}, True, True)

        if inputs.get("agent_active"):
            return ("crew", "CLAUDE", "Agents working", -1.0, {}, False, False)

        sp = inputs.get("spotify")
        front = (inputs.get("front_app") or "").strip()
        if sp and sp.get("state") == "playing" and front.lower() == "spotify":
            prog = round(sp["pos"] / sp["dur"], 3) if sp.get("dur") else -1.0
            return ("music", "SPOTIFY", f"{sp['title']} · {sp['artist']}"[:46], prog, sp, False, False)

        if self.build_state and self.build_state.get("active") and front.lower() in CODING_APPS:
            b = self.build_state
            elapsed = int(max(0, time.monotonic() - b["started"]))
            payload = {
                "project": b["project"],
                "pct": b["pct"],
                "elapsed_s": elapsed,
            }
            if b.get("tests"):
                payload["tests"] = b["tests"]
            return ("build", front.upper()[:16], f"Building {b['project']}", b["pct"] / 100.0, payload, False, False)

        idle_s = int(inputs.get("idle_s") or 0)
        is_night = local_hour >= 23 or local_hour < 6
        if is_night and idle_s >= 60:
            return ("night", "NIGHT", "Quiet hours", -1.0, {}, False, False)
        if idle_s >= 600 and (local_hour >= 22 or local_hour < 7):
            return ("night", "AWAY", "Mac mini idle", -1.0, {}, False, False)

        app_label = front.upper()[:16] if front else "MAC MINI"
        line = f"{front} active" if front else "Mac mini healthy"
        return ("orbit", app_label, line[:46], -1.0, {}, False, False)

    def decide(self, inputs, now=None, local_hour=None):
        """Compute the context message dict to send to the board."""
        now = time.monotonic() if now is None else now
        if local_hour is None:
            local_hour = time.localtime().tm_hour

        face, app, line, progress, payload, pin, immediate = self._raw_pick(inputs, local_hour)

        if self.locked_face and not pin:
            chosen = self.locked_face
        elif immediate or face == self.current_face:
            self.current_face = face
            self.pending_face = None
            chosen = face
        else:
            if self.pending_face != face:
                self.pending_face = face
                self.pending_since = now
            if (now - self.pending_since) >= HOLD_S:
                self.current_face = face
                self.pending_face = None
            chosen = self.current_face

        return {
            "t": "context",
            "face": chosen,
            "app": app,
            "progress": progress,
            "line": line,
            "accent": ACCENTS.get(chosen, "#e07a5f"),
            "payload": payload if chosen == face else {},
            "pin": bool(pin),
        }

    def check_sys_events(self, sys_msg, now=None):
        """Return a rate-limited pop-in event if Mac mini is hot or RAM > 90%."""
        now = time.monotonic() if now is None else now
        if not sys_msg:
            return None
        cpu = sys_msg.get("cpu", 0)
        therm = sys_msg.get("therm", 0)
        ram = sys_msg.get("ram", 0)

        if therm >= 2 or cpu > 92:
            if self._hot_since is None:
                self._hot_since = now
            if therm >= 2 or (now - self._hot_since) >= 60.0:
                if (now - self._last_event_at) >= EVENT_COOLDOWN_S:
                    self._last_event_at = now
                    return {
                        "t": "event",
                        "kind": "hot",
                        "text": f"Mac mini running hot ({cpu}% CPU)",
                        "mood": "worried",
                        "target": "orbit",
                    }
        else:
            self._hot_since = None

        if ram > 90 and (now - self._last_event_at) >= EVENT_COOLDOWN_S:
            self._last_event_at = now
            return {
                "t": "event",
                "kind": "ram",
                "text": f"Memory is tight ({ram}% RAM)",
                "mood": "worried",
                "target": "orbit",
            }
        return None
