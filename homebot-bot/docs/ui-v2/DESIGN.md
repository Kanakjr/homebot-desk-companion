# HomeBot board UI v2: Context deck + Orbit + Crew

Decided by Kanak 2026-12-18. Replaces v1 "Pumpkin always home" (branch `pumpkin-home-ui`,
flashed 2026-12-17). Mockups: https://claude.ai/artifact/FUJbhdBTgcJbbGyhRK64tQ (row 2; chosen
Orbit, Deck, Crew). Local copies of the mockup sources: `mockups/`.

This is the agreed design text. Where it disagreed with the real code, the text is corrected
in place and each correction is marked **[corrected]** and listed in
[Corrections against the code](#corrections-against-the-code) at the end.

## 1 Principles

- Stats lead: most of the time the board shows the Mac's state as rings readable from across
  the desk; little text.
- The screen follows context: front app on the Mac, what's playing, whether agents run, time of day.
- Pumpkin is not always on: pops in for events and transitions, then leaves.
  **[updated 2026-12-18]** The pop-in character is no longer Pumpkin but a tiny, low-detail pixel
  cat mascot (original design) that can run around the rim; "Pumpkin" below means this mascot.
- Kept from v1: true black, one accent per context, Inter text, always on, rotated 180, v1 touch filters.

## 2 Architecture

Mac companion (Python, launchd) = stats sampler, front app/idle/mic watcher, Claude Code hook
receiver (local HTTP), usage reader (~/.claude logs), build hook (`hb-notify`), cinema
plugin/HomeBot media, and the CONTEXT ENGINE that picks the face and sends a `context` message
over the existing TCP link. Board = deck manager + faces/cards; board can override for a while
(manual swipe/lock).

**[corrected]** The companion is stdlib-only today (no venv under launchd); its `SysStats` uses
`ps`, `sysctl`, `df` and ctypes for the thermal state. "psutil" below means "these numbers",
not the package; whether to add psutil is open question 5 in DECISIONS.md. The plan keeps stdlib.

## 3 Context rules (priority)

1. Film playing (cinema plugin) → Film.
2. Any Claude Code session waiting for input → Crew pinned + Pumpkin pops.
3. ~~Calendar event now, or mic in use with Meet/Zoom in front → Meeting.~~ **Parked 2026-12-18.**
4. ≥1 Claude Code session active in last 2 min → Crew.
5. Music playing and Spotify in front → Music.
6. Coding app in front (Xcode, VS Code, Cursor, Terminal, iTerm) with a build running → Build.
7. ~~06-10 first activity of the day → Morning brief (once until dismissed).~~ **Parked 2026-12-18.**
8. 23-06 or Mac idle >10 min at night → Night (dim clock, Pumpkin asleep).
9. Else → Orbit.

Switching: a context must hold 5 s (rules 1 and 2 immediate); a card you swipe to stays 60 s;
swipe down locks/unlocks.

Notes from the code: v1 already enters movie mode when the companion's `np` says `playing`
(rule 1 exists today), and already dims 23-06 after 60 s idle (rule 8's board half exists).

## 4 Faces (466x466)

**Orbit (default):** rings 22px, track #1d1a20: CPU r196 #ff9b6a, RAM r168 #ffd166, Disk r140
#7cc4ff, Net r112 #8be0a8; focused ring full opacity, others 38%. Outer context ring r222 8px =
task progress (build/film/track/meeting) or day progress. Centre: context label (app, accent),
context line, big focused value, label+detail, 4 lens dots. Twist rim 45°/step = change metric;
tap centre = top 3 processes.
(Radii here are ring centre-lines as in the SVG mockup; `fast_ring_draw` takes the *outer* radius,
so CPU is `fast_ring_draw(..., 196 + 11, 22, ...)`.)

**Crew:** up to 4 agent blobs (~60x56) at N/E/S/W, colour = hash of repo, name below. States:
working (bob, "…"), waiting (yellow halo, "!", bounce), done (45%, closed eyes, ✓, fades after
10 min), error (red badge). Centre: number working, or the selected agent's task + last step.
Rim = Claude usage of the 5h window (amber ≥60, red ≥80) with "USAGE n% · RESETS …". Tap agent =
details. Pumpkin bubble "X wants to run Y" + "Show it on my Mac" (brings that terminal to front).
The board never approves a tool call. With no agents, Crew falls back to Orbit.

**Context cards:** Build (elapsed, project %, tests, changes, CPU/RAM, focus minutes); Film (v1
movie mode restyled: seek ring, −10/+30, play/pause, left·ends, lights chip); Music (disc,
title/artist, twist=volume); Meeting (elapsed timer, title, ends, mic/camera chips,
notifications held); Morning (temp, forecast, air, first event); Night/Away (dim clock #5a4c6e);
Room (v1 lights/air dial).

**Deck** = [context card, Mac (Orbit), Room], bottom dots (current 22px wide, others 8px).
When the context is Orbit itself, the deck is [Orbit, Room].

## 5 Gestures

| Gesture | Does |
|---|---|
| Swipe left / right | next / previous card in the deck |
| Swipe down | lock / unlock the current card (stops following context) |
| Swipe up | Room sheet (lights, scenes) |
| Twist rim (drag along the bezel, r ≥ 160) | the card's dial: metric / volume / seek / brightness |
| Tap | the card's main action |
| Hold 480 ms | scene wheel (Movie, Chill, Focus, Sleep, All off), as v1 |
| Tap Pumpkin | open the card his event belongs to |

Swipe threshold 40 px on the dominant axis and tap slop 12 px, as v1 (`touch_hook` in ui.cpp).
A cancelled touch (`board_touch_take_cancel()`) does nothing.

## 6 Pumpkin pop-ins (now: the pixel cat mascot)

**[updated 2026-12-18]** Same behaviour, new character: a small pixel-art cat (about a 16x16 grid
drawn at 4-6 px per cell, so 64-96 px on screen), a handful of frames (idle, walk, happy,
surprised, worried, sleep), drawn as filled rects (no sprite pack, tiny flash cost). It can
walk along the rim between pop-ins on busy cards. Options are being sketched for Kanak to pick.

Slides up from the bottom (160px cat, spring ease), bubble above, hides after 6 s or on tap,
looks up at the bubble, mood happy/surprised/worried. Triggers: agent waiting, agent done, build
done/failed, 50 min focus stretch, door opened, Mac hot (CPU >92% for 60 s or thermal serious),
RAM >90%, film ended, usage >80%. At most once per 2 min (agent waiting excepted); held during
meetings; asleep on Night card.

## 7 Protocol (JSON lines)

The full contract, reconciled with `companion.py` and `src/companion.cpp`, is
[PROTOCOL.md](PROTOCOL.md). Summary of what v2 adds:

companion→board:
- **[corrected]** `{"t":"sys", cpu, ram, disk, therm, ram_gb, ram_total_gb, disk_free_gb, net_down, net_up, top_cpu:[[name,pct]x3], top_ram:[[name,gb]x3]}` every 2 s.
  The design called this `stats` with `thermal` as a string; the board already parses `sys`
  with `therm` as 0-3 (nominal, fair, serious, critical), so v2 extends `sys` instead.
- `{"t":"context", face:"orbit|build|film|music|meet|crew|morning|night", app, progress, line, accent, payload}` on change.
- `{"t":"agents", sessions:[{id,repo,task,step,state:"working|waiting|done|error",since}], usage:{pct,resets_in_min}}` on change + every 30 s.
- `{"t":"event", kind:"agent_waiting|agent_done|build_done|build_fail|door|hot|ram|stretch|film_end|usage", text, mood, target}`.
  (`event` also exists board→companion for `{"t":"event","e":"pet"}`; the direction tells them apart.)

board→companion:
- **[corrected]** `{"t":"cmd","a":"toggle|play|pause|seek|seek_rel|vol|next","v":n}` stays the media
  command (the design's `{"t":"cmd","do":"media",action}` would break movie mode and the hub).
- `{"t":"focus_session", id}` and `{"t":"lock", face}` (the design's `cmd`/`do` variants, as their own types).

Sources: CPU/RAM/disk/net from `ps`/`vm_stat`/`sysctl`/`df`/`netstat -ib`; NSProcessInfo.thermalState
(already used); front app via NSWorkspace (ctypes/objc) or `lsappinfo front`; `ioreg` HIDIdleTime;
CoreAudio DeviceIsRunningSomewhere for mic; calendar TBD (icalBuddy or Google API); Claude Code
hooks in `~/.claude/settings.json` (SessionStart, UserPromptSubmit, PreToolUse, Notification,
Stop, SessionEnd) post to the companion with session id, cwd, tool; usage from Claude Code local
JSONL logs (ccusage-style); builds via `hb-notify build start|progress N|done|fail`; film/music
via cinema plugin and HomeBot media.

## 8 Open questions

1. ~~Which Mac to follow?~~ The Mac mini only.
2. ~~Calendar source?~~ Parked with Morning and Meeting.
3. ~~OK to install the cinema plugin now?~~ Yes.
4. ~~Should Chill/Focus turn on lights that are off?~~ They become HomeBot scenes that do it.

More (from the code) in [DECISIONS.md](DECISIONS.md).

## Corrections against the code

| Design said | Code has | Changed to |
|---|---|---|
| `{"t":"stats"}` every 2 s, `thermal` string | `{"t":"sys",cpu,ram,disk,therm}` every 5 s, `therm` 0-3, parsed by `companion.cpp` into `MacStats` | extend `sys`, keep `therm` 0-3, go to 2 s |
| `{"t":"cmd","do":"media",action}` | `{"t":"cmd","a":...,"v":n}` used by movie mode and forwarded to the cinema app | keep `a`/`v` for media; new types `focus_session`, `lock` |
| psutil | stdlib only (launchd runs system/Homebrew Python, no venv) | stdlib equivalents; psutil is an open question |
| hooks "curl the companion" | companion only has the TCP port 8345 | new local HTTP listener on 127.0.0.1 (see PROTOCOL.md) |
| Ring radii | `fast_ring_draw` takes the outer radius | note added under Orbit |
