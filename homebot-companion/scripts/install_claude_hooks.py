#!/usr/bin/env python3
"""Safe Claude Code hooks installer for HomeBot Companion (defaults to --dry-run).

Never writes ~/.claude/settings.json unless --apply is explicitly passed.
Only wires read-only notification hooks to ~/HomeServer/Apps/homebot-companion/bin/hb-claude-hook.
"""
import argparse
import difflib
import json
import os
import shutil
import time

HOOK_CMD = os.path.expanduser("~/HomeServer/Apps/homebot-companion/bin/hb-claude-hook")
SETTINGS_PATH = os.path.expanduser("~/.claude/settings.json")
EVENTS = ("SessionStart", "UserPromptSubmit", "PreToolUse", "Notification", "Stop", "SessionEnd")


def merge_hooks(existing):
    out = json.loads(json.dumps(existing)) if isinstance(existing, dict) else {}
    hooks = out.setdefault("hooks", {})
    for ev in EVENTS:
        entries = hooks.setdefault(ev, [])
        already = any(
            isinstance(e, dict)
            and any(isinstance(h, dict) and h.get("command") == HOOK_CMD for h in (e.get("hooks") or []))
            for e in entries
        )
        if not already:
            entries.append({"matcher": "", "hooks": [{"type": "command", "command": HOOK_CMD}]})
    return out


def main():
    ap = argparse.ArgumentParser(description="Preview or install HomeBot Claude Code hooks.")
    ap.add_argument("--apply", action="store_true", help="Write changes to ~/.claude/settings.json (creates backup first)")
    ap.add_argument("--path", default=SETTINGS_PATH, help="Settings JSON path")
    args = ap.parse_args()

    path = os.path.expanduser(args.path)
    if os.path.exists(path):
        with open(path, "r", encoding="utf-8") as f:
            before_text = f.read()
        existing = json.loads(before_text) if before_text.strip() else {}
    else:
        before_text = "{}\n"
        existing = {}

    after = merge_hooks(existing)
    after_text = json.dumps(after, indent=2) + "\n"

    diff = list(difflib.unified_diff(
        before_text.splitlines(True),
        after_text.splitlines(True),
        fromfile=path,
        tofile=path + " (proposed)",
    ))
    if not diff:
        print("All HomeBot hooks are already installed.")
        return
    print("".join(diff))

    if not args.apply:
        print("\n[dry-run] No files modified. Re-run with --apply after reviewing the diff above.")
        return

    backup = f"{path}.pre-homebot-{time.strftime('%Y-%m-%d-%H%M%S')}"
    if os.path.exists(path):
        shutil.copy2(path, backup)
        print(f"Backed up existing settings to {backup}")
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write(after_text)
    print(f"Updated {path}")


if __name__ == "__main__":
    main()
