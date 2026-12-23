# Companion ↔ board protocol (v1 today + v2 additions)

Transport: one TCP connection from the board to the companion (default port 8345, LAN),
newline-delimited JSON, one object per line, max 8192 bytes a line (`MAX_LINE` in
`companion.py`). Every message has `"t"` (type). Unknown types and unknown fields are ignored
on both sides, so either side can be upgraded first.

Code: hub side `homebot-companion/companion.py` (`Hub.dispatch`, `broadcast_boards`), board side
`homebot-bot/src/companion.cpp` (`handle()` parser, `companion_cmd`, `companion_ambience`).
The board sends with `send_now()` and parses with ArduinoJson; structs live in
`src/companion_types.h` so the simulator can use them.

Status column: **v1** = exists and is used today. **v2** = planned in PLAN.md, not built.

## Handshake

| Dir | Message | Status |
|---|---|---|
| board→hub | `{"t":"hello","role":"board","token":"…","fw":"homebot-bot pumpkin-home 1","w":466,"h":466}` | v1 |
| cinema→hub | `{"t":"hello","role":"cinema","token":"…"}` | v1 |

Tokens: `COMPANION_BOARD_TOKEN` / `COMPANION_CINEMA_TOKEN` in the installed `.env`; the board's
copy is in `secrets.h` (`make secrets`). Wrong token = connection closed. Discovery: Bonjour
`_homebot-companion._tcp`, after trying `COMPANION_HOST` (default the HomeBot host).
v2 bumps `fw` (e.g. `homebot-bot ui-v2 1`) so the hub can log which UI a board runs.

## Keepalive

| Dir | Message | Status |
|---|---|---|
| hub→board | `{"t":"ping"}` every 15 s; board answers `{"t":"pong"}`; no traffic for 45 s = dead | v1 |

## Hub → board

| Message | When | Fields | Status |
|---|---|---|---|
| `np` | now-playing change from the cinema app | `title, sub, kind (movie/episode), poster, dur, pos (s), state (playing/paused/idle), vol (0-100), target` | v1 |
| `tick` | every 5 s while playing | `pos, state` | v1 |
| `mood` | reserved, board ignores it | `mood, hold` | v1 (unused). v2: superseded by `event`; leave the parser branch as a no-op |
| `sys` | every 5 s while a board is connected, and once on connect | `cpu, ram, disk` (%), `therm` (0 nominal, 1 fair, 2 serious, 3 critical) | v1 |
| `sys` (extended) | every 2 s | v1 fields plus `ram_gb, ram_total_gb, disk_free_gb, net_down, net_up` (MB/s, 1 decimal), `top_cpu: [[name, pct] ×3]`, `top_ram: [[name, gb] ×3]` | v2 |
| `context` | on change (after the engine's hold time) and once on connect | `face` (`orbit|build|film|music|meet|crew|morning|night`), `app` (label, upper-case for display, e.g. `XCODE`), `progress` (0..1 or -1 = day progress), `line` (one line of text), `accent` (`#rrggbb`), `payload` (object, per face, see below), `pin` (bool, true for rule 2) | v2 |
| `agents` | on change + every 8 s | see **Agents** below. Always under 1,400 bytes: the board drops a line over 1,536 whole | 2.5 |
| `event` | when a trigger fires (the hub rate-limits) | `kind` (`agent_waiting|agent_done|recap|build_done|build_fail|door|hot|ram|stretch|film_end|usage`), `text` (≤ 60 chars), `mood` (`happy|surprised|worried`), `target` (face to open on tap, e.g. `crew`), optional `id` (session id) | v2 |
| `voice` | a voice assistant on the Mac changes state (and every 10 s while active) | `state` (`wake|listening|thinking|speaking|idle`); the board hides the screen after 30 s of silence | voice |

### Agents (2.5)

```json
{"t":"agents",
 "sessions":[{"id":"…","repo":"shop","provider":"claude","step":"Finished","state":"done",
              "run_s":252,"ago_s":48,"edits":3,"bg":1,"result":"Fixed the login bug. All 42 tests pass."}],
 "today":{"runs":6,"mins":134,"edits":23,"commits":9,"hours":"000000000124310242100000"},
 "limits":{"five_hour":{"pct":42,"reset_min":95},"seven_day":{"pct":18,"reset_min":5000}}}
```

- `sessions`: at most 4, waiting first, then working, then finished (kept for an hour).
  `run_s` = how long the run took, or has taken so far. `ago_s` = finished this long ago. `edits` = files edited.
  `bg` = background tasks still running. `result` = the opening of the agent's final message, at most 150 ASCII
  characters with secrets, addresses, links and folder paths removed (`agent_text.py`).
- `today`: one run = a prompt until the agent stops. `mins` adds up parallel agents. `hours` = 24 digits, 0 (idle) to 4 (busy).
  `commits` = your commits today in the repos agents worked in; missing until counted.
- `limits`: **only real figures.** They come from the optional status line (`bin/hb-statusline`, dropped
  after 30 minutes without news) or from a session that hit a limit. Missing = unknown; the board then shows the day ring.
  The old `usage` and `gemini_usage` percentages were guesses against a made-up cap and are gone.

`context.payload` by face (all fields optional; the board shows what it gets):

| face | payload |
|---|---|
| `build` | `{project, pct, elapsed_s, tests:{pass,fail}, changes, focus_min}` |
| `film` | none: Film uses `np`/`tick` as movie mode does today |
| `music` | `{title, artist, pos, dur, vol}` |
| `meet` | `{title, started, ends, mic:"on|off|unknown", camera:"on|off|unknown", held}` |
| `morning` | `{temp, forecast, air, first_event:{title, at}}` |
| `night` | `{alarm}` |
| `crew` | none: Crew uses `agents` |
| `orbit` | none: Orbit uses `sys` |

Home data (lights, purifier, temperature, PM2.5, door, printer) keeps coming from the HomeBot
API on the board's own poll (`homebot_api.*`), not over this link.

## Board → hub

| Message | Does | Status |
|---|---|---|
| `{"t":"cmd","a":"toggle|play|pause|seek|seek_rel|vol|next","v":n}` | player command, forwarded to the cinema app as `{"t":"cmd","action":…,"payload":…}` | v1 |
| `{"t":"amb","preset":"movie|pause|bright|off"}` | room ambience through HomeBot (dry run until `AMBIENCE=on`) | v1 |
| `{"t":"event","e":"pet"}` | logged only | v1 |
| `{"t":"focus_session","id":"…"}` | bring that Claude Code session's window to the front on the Mac. **Never** approves or answers anything | v2 |
| `{"t":"lock","face":"…"}` / `{"t":"lock","face":null}` | the user locked/unlocked a card; the hub stops/starts switching faces (it keeps sending `context` updates for the locked face) | v2 |
| `{"t":"seen","kind":"…"}` | the user tapped or dismissed a pop-in (lets the hub stop repeating it) | v2 |

## Local HTTP for hooks (v2, Mac only)

New listener in the companion, **127.0.0.1 only** (default port 8346, `COMPANION_HOOK_PORT`),
authenticated with `COMPANION_HOOK_TOKEN` from `.env` in an `X-Hook-Token` header.

| Endpoint | Body | From |
|---|---|---|
| `POST /claude` | the Claude Code hook JSON from stdin as-is (`hook_event_name`, `session_id`, `cwd`, `tool_name`, `message`, …) | `hb-claude-hook` script, called by hooks in `~/.claude/settings.json` |
| `POST /build` | `{"op":"start|progress|done|fail","project":…,"pct":…,"tests":…}` | `hb-notify build …` |
| `POST /limits` | `{"five_hour":{"used_percentage":42,"resets_at":unix},"seven_day":{…}}` | `hb-statusline` |
| `GET /state` | returns the engine's current inputs and decision (for debugging) | you |

The hub keeps only: session id, repo name (basename of cwd), last event, tool name, a one-line step, timestamps, the
number of files edited, and the one- or two-sentence `result` above. The hook script drops everything else before it sends
(prompts, file contents, tool output). Results live in memory only; `agents_today.json` holds the day's counts and the folders
agents worked in, no text. Results go to the board over the LAN on the token-authenticated link, which isn't encrypted.
