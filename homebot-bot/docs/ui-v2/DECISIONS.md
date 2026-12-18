# Decisions and open questions

Newest last. Each entry: what was decided, why, and where it lives.

## Log

**2026-11-19: First firmware on the board.** Tileview pages (Lights, Devices, Scenes, Ask, Face)
talking to the HomeBot API. See `../../README.md`.

**2026-11-27: Touch and rendering performance.** Touch sampled by its own 100 Hz task into a queue;
`fast_ring` for big rings; -O2. Full-screen frames bottom out at ~32 ms (QSPI transfer).

**2026-12-17: Pumpkin the orange tabby replaces the old cat** (`74db865`).

**2026-12-17: v1 "Pumpkin is the home screen" built and flashed** (branch `pumpkin-home-ui`).
Kanak found page scrolling bad and wanted something more intuitive. Pumpkin home with a collar of
status arcs, edge swipes for Lights/Air, Music, Mac rings, Clock/News, a hold-for-scene wheel,
movie mode restyle. Mac health (`sys`: CPU, RAM, disk, thermal state) added to the companion and
deployed. Overlays switch in one frame because fades cost ~100 ms/frame.

**2026-12-17: Phantom touches investigated.** Kanak saw "auto touches". A 13-minute untouched
capture with raw FT3168 logging showed **zero contacts**; the likely cause was the self-driving
`BENCH=1` build on the board at that moment (plus board resets when the serial port is opened).
The panel does NACK on I2C about every 13.8 s and once for ~4 s in a row; v1's code read an error
mid-touch as a lift. Fixes (`3468b32`, `6370a32`): a press needs 40 ms, a release 20 ms, errors keep
state, 5 errors in a row cancel the touch so no tap/wheel/scene can fire. Kept in v2.

**2026-12-18: Kanak rejected the always-on Pumpkin.** "Pumpkin can come in and pop in. I don't want
Pumpkin to be always on. The MacBook stats look way better to show, and it should change based on
context." He asked for a design cycle (several bold concepts, gestures, data, how it changes per app
and time) before building.

**2026-12-18: Design cycle.** Two canvases: "Pumpkin board UI mockup" row 2 (Orbit, Liquid, Context
deck, Day dial, Process planets, Crew) and "HomeBot context-aware screen concepts" (context engine,
Mac Pulse, Pumpkin pop-ins, Focus and meetings, Claude watcher, Media and night, Home glance,
gesture map). Inspiration: two YouTube shorts Kanak shared, "I Gave My AI Agents a Body (ESP32 Round
Screen)" (agents as creatures on a round screen) and a Clawdmeter-style Claude usage meter.

**2026-12-18: Chosen: Context deck decides what shows + Orbit as the default face + Crew card when
agents run.** Not chosen: Liquid, Day dial, Process planets. Pumpkin becomes a pop-in layer. The
agreed spec is [DESIGN.md](DESIGN.md); the plan is [PLAN.md](PLAN.md). Before any development the
project was arranged and documented so another agent can pick it up (this branch, `ui-v2-plan`).

**2026-12-18: Protocol reconciled with the code** (see DESIGN.md "Corrections"): extend `sys`
instead of a new `stats`; keep `cmd`/`a` for media; new `focus_session`, `lock`, `seen` types; hooks
reach the companion over a new 127.0.0.1 HTTP listener.

**Standing rule: the board never approves a Claude Code tool call.** The agent card only shows
status and brings the session's window forward on the Mac.

**2026-12-18: Kanak's answers** (to the questions from the plan):
- Only the **Mac mini** is followed; no MacBook.
- **No morning brief** (and no calendar-driven cards) for now. Morning and Meeting are parked.
- **Install the cinema plugin**: approved.
- **Chill and Focus become HomeBot scenes** that do everything (including turning lights on);
  the scene wheel runs the scenes instead of setting lights itself.
- **Claude Code hooks: approved**, for Crew. Show Claude usage too; an estimate is fine, and the
  real usage is better if it can be queried.
- **The v2 swipes are OK** (left/right deck, down lock, up Room).
- **Pumpkin is out as the pop-in character.** Kanak wants something much less detailed, in the
  spirit of a coding-bot mascot: a very small, simple pixel-style cat that runs around. Original
  design, not a copy of anyone's mascot. Pumpkin's sprite pipeline (`tools/cat/`) stays in the
  repo until the new mascot replaces it.
- The project gets its **own private GitHub repository** (it was only in the local HomeServer git).

## Open questions (answered 2026-12-18 unless marked open)

1. ~~Which Mac to follow?~~ Mac mini only. **Which Mac to follow?** The Mac mini the board is plugged into, or also a MacBook? (Agents and
   front app on another Mac would need a second companion or a forwarder.)
2. ~~Calendar source~~ parked (no Morning/Meeting for now). **Calendar source** for Meeting and Morning: Google Calendar or iCloud (macOS Calendar)?
3. ~~Install the cinema plugin now?~~ Yes. Still open: which lights cinema dims and whether ambience goes live. **Install the cinema plugin now?** (Written, not installed.) And which lights should cinema dim
   (`AMBIENCE_LIGHTS`), and may ambience go live (`AMBIENCE=on`)?
4. ~~Chill/Focus and lights~~ They become HomeBot scenes. **Should Chill/Focus turn on lights that are off?** (v1 does.)
5. **Open.** **psutil or stdlib?** The companion is stdlib-only today; the plan keeps it that way using
   `ps`/`vm_stat`/`netstat`. psutil would need a venv for the launchd service.
6. ~~Hooks~~ Yes. **OK to add Claude Code hooks to `~/.claude/settings.json`?** Needed for Crew. The installer backs
   up the file and can uninstall its own entries. Every hook call is local and fast.
7. ~~Usage~~ Estimate is fine; query the real usage if possible. **Usage %** can only be estimated from local logs (no official limit to divide by). Is an
   estimate labelled "≈" fine, or should the rim show tokens / time-to-reset instead?
8. ~~Gestures~~ OK. **Gesture change from v1:** in v1 swipes open Lights (right), Music (left), Mac (up), Clock (down).
   In v2 left/right move through the deck, down locks, up opens the Room sheet. OK to relearn?
9. ~~Pop-in cat~~ Replaced by a tiny pixel cat mascot (see the log). **Pop-in cat size:** a new 160 px sprite pack (~120 KB flash) as designed, or reuse the 210 px movie pack?
