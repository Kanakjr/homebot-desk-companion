# AGENTS.md: homebot-companion (Mac service for the round board)

Read this first if you are a coding agent working on the companion. The board firmware is
`../homebot-bot/` (start with its `AGENTS.md`); the v2 plan that changes this service is
`../homebot-bot/docs/ui-v2/PLAN.md` (milestone M1) and the message contract is
`../homebot-bot/docs/ui-v2/PROTOCOL.md`.

## What this is

A small **stdlib-only** Python service on the Mac mini (HomeServer), run by launchd as
`com.homebot.companion`. It is the hub between:

- the **round AMOLED board** (dials in over TCP, role `board`),
- the **cinema app's plugin** (dials in, role `cinema`, sends now-playing, receives player commands),
- **HomeBot core** (`http://127.0.0.1:8321`) for room ambience (lights, purifier),
- the Mac itself: `sys` stats (CPU, RAM, disk, thermal state) every 5 s while a board is connected.

One TCP port (default **8345**), newline-delimited JSON. The protocol is documented at the top of
`companion.py` and, with the v2 additions, in `../homebot-bot/docs/ui-v2/PROTOCOL.md`.

## Where it lives

| | |
|---|---|
| Source (edit here) | `homebot-companion/` in this repo |
| Installed copy (runs) | `~/HomeServer/Apps/homebot-companion/` (`companion.py`, `fake_player.py`, `README.md`, `.env`, `companion.log`) |
| launchd plist | `~/Library/LaunchAgents/com.homebot.companion.plist` (from `com.homebot.companion.plist.in`) |
| Secrets | the installed `.env` (board and cinema tokens, ambience settings). Never print or commit it |

## Files

```
companion.py                  the hub (Config, HomeBot, Ambience, SysStats, Hub, Bonjour, main)
test_companion.py             unit tests (python -m unittest)
fake_player.py                fake cinema client for testing movie mode without the cinema app
cinema-plugin/                the cinema app plugin (written, NOT installed: needs Kanak's OK)
scripts/enable_cinema_plugin.py
env.example                   template for the installed .env
com.homebot.companion.plist.in
Makefile                      test / install / restart / logs / status / uninstall
```

## Commands

```bash
make test        # unit tests
make install     # copy to ~/HomeServer/Apps/homebot-companion, create .env once, (re)load launchd
make restart     # launchctl kickstart -k
make logs        # tail the log
make status
```

Run a second copy for testing without touching the live one:
`COMPANION_PORT=8399 python3 companion.py` (reads `.env` from the current folder if present).

## Conventions

- **Stdlib only** (launchd runs Homebrew's python3 without a venv). Shell out to macOS tools
  (`ps`, `sysctl`, `df`, `vm_stat`, `netstat`, `ioreg`, `osascript`) or use ctypes; keep each call
  fast and off the asyncio loop when it can block.
- Tokens are compared with `secrets.compare_digest`. New listeners bind to 127.0.0.1 unless they
  must be on the LAN.
- Unknown message types and fields are ignored, so the board and the companion can be upgraded
  in either order.
- Add a test for every new message or rule.
- Repo rules: public GitHub repo `Kanakjr/homebot-desk-companion`; run `gitleaks git --pre-commit --staged --redact`
  before committing. Never commit `.env` or `plugins.json`.

## Home panel (cinema player)

`{"t": "home"}` messages, documented at the top of `companion.py`: the auto-dim switch (`home.json`) and scenes.
A scene holds until playback has been idle for `HOLD_GRACE_S`. The panel is `plugins/companion/` in the cinema repo.

## Safety rules

1. Replacing the installed companion changes a live service: get Kanak's OK, back up the file first
   (`companion.py.pre-<what>-<date>`), restart, check the log and that the board reconnects, and
   report how to revert (copy the backup back, `make restart`).
2. Don't install the cinema plugin, edit `~/.claude/settings.json` (Claude Code hooks), or change the
   installed `.env` (e.g. `AMBIENCE=on`) without Kanak's OK.
3. The companion never approves or answers Claude Code prompts; `focus_session` only brings a window forward.

## State (2026-12-19)

Live service runs **Watch OS 2.1 Plugin Architecture** (`~/HomeServer/Apps/homebot-companion/`, pre-watchos backups `*.pre-watchos-2026-12-19`):
- `plugin_manager.py` auto-loads `plugins/*.py`, persists order/toggles/settings in `plugins.json` (gitignored; template `plugins.example.json`), and renders declarative JSON tiles (`tiles_meta`, `tile`) over TCP `:8345`.
- `hookserver.py` serves localhost **Web Tile Store UI** (`http://127.0.0.1:8346/`), tile APIs (`/tiles`, `/tiles/toggle`, `/tiles/move`, `/tiles/settings`), plus token-gated `/claude`, `/build`, `/state`.
- `agents.py` tracks Claude Code hooks and finds active Antigravity/Gemini transcripts. `agent_text.py` turns the final message into a short redacted result, `agent_day.py` keeps today's counts (`agents_today.json`). Plan limits are real figures or missing, never estimated.
- Built-in plugins: `room_homebot.py`, `sys_pulse.py`, `git_streak.py` (real `gh api graphql` + local git fallback), `mac_macros.py` (safe `pmset`/`caffeinate`/`osascript` controls), plus optional store tiles `printer_3d.py`, `calendar_next.py`, `health_ops.py`.
- Tests: `make test` runs all five suites.
