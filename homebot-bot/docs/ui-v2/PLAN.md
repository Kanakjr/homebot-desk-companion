# UI v2 implementation plan: Context deck + Orbit + Crew

Status: **planned, nothing built.** Written 2026-12-18 on branch `ui-v2-plan` (off
`pumpkin-home-ui`). Read [DESIGN.md](DESIGN.md) for the look, [PROTOCOL.md](PROTOCOL.md) for the
message contract, [DECISIONS.md](DECISIONS.md) for why and what is still open, and
`../../AGENTS.md` for build commands, conventions and safety rules.

## 0 Where things stand

### Branches (local HomeServer git, no remote, nothing pushed)

| Branch | What | State |
|---|---|---|
| `main` | untouched by this work | |
| `claude/movie-cat` | movie mode + cat, the base of v1 | merged into `pumpkin-home-ui` history |
| `pumpkin-home-ui` | **v1**: Pumpkin home, collar, swipe overlays, scene wheel, movie restyle, Mac `sys` stats, touch debounce | on the board (`6370a32`), not merged to main |
| `ui-v2-plan` | this plan, AGENTS.md, docs, tidied tools | docs only, no feature code |

Work for v2 should start on a new branch off `ui-v2-plan` (e.g. `ui-v2`), one milestone per
group of commits. Ask Kanak before merging anything into `main`.

### The board

Waveshare ESP32-S3-Touch-AMOLED-1.43 on the Mac mini's USB (`/dev/cu.usbmodem*`), running v1:
boots to Pumpkin, Wi-Fi joins, HomeBot health 200, companion connected, face 28-39 fps at
6-7 ms/frame, internal heap ~120 KB free (lowest ~106 KB), flash 68% of 3 MB.

### The companion

Source `homebot-companion/` in this repo; installed copy at `~/HomeServer/Apps/homebot-companion`
(launchd `com.homebot.companion`, port 8345). Deployed 2026-12-17 with `sys` stats; backup of the
previous version at `companion.py.pre-sys-2026-12-17`. The cinema plugin
(`homebot-companion/cinema-plugin/`) is written but **not installed** (needs Kanak's OK).

### v1 → v2: keep, change, delete

| v1 piece (file) | v2 |
|---|---|
| `src/board/*` incl. touch debounce, `board_touch_take_cancel()` | keep as is |
| `src/homebot_api.*` (HomeBot poll, job queue, `HbSnapshot`, actions) | keep |
| `src/fast_ring.*` | keep; every ring in v2 uses it |
| `src/companion.*` | keep the link; move the JSON → struct parsing into an Arduino-free `companion_msg.cpp` so the simulator can feed it (M2) |
| `src/cat.*` + `tools/cat/make_cat.py` | keep; add a pop-in sized pack (M5) |
| `src/face.*` (moods, reactions, gaze, bubble) | keep the mood/reaction engine; it drives the pop-in cat instead of a full-screen face (M5) |
| `src/movie.*` | becomes the Film card (M4), restyled to the deck look; logic (seek, ±, pause→sleepy) stays |
| `ui.cpp` `touch_hook` gesture state machine | keep, re-targeted: swipes = deck navigation, swipe down = lock, swipe up = Room sheet |
| `ui.cpp` Dial (`dial_*`, `dial_grab`) | keep; Room and Music use it, Film uses a 360° variant |
| `ui.cpp` scene wheel (`wheel_*`, `run_scene`, `find_action`, `set_all_lights`) | keep, move to `wheel.cpp` |
| `ui.cpp` Lights & air overlay (`build_lights`, `render_lights`, `lt_*`) | becomes the Room card / sheet |
| `ui.cpp` Music overlay (`build_music`, `md_*`) | becomes the Music card (HomeBot media) |
| `ui.cpp` Mac rings overlay (`build_mac`, `mac_draw_cb`) | **delete**; Orbit replaces it (reuse the ring drawing code) |
| `ui.cpp` Clock & news overlay (`build_clock`, `render_clock`) | **delete** as a screen; its clock/date/temp bits go to Night and Morning |
| `ui.cpp` Home (`build_home`, collar, `collar_hit`, `open_from_home`, `close_to_home`, overlay switching) | **delete**; the deck replaces it |
| `ui.cpp` toast, `show_toast` | keep |
| `ui.cpp` night dim, IMU tick, power tick | keep; night dim becomes the Night card's brightness |
| `ui.cpp` Pending commands (`pend_*`, optimistic UI) | keep, used by Room and Music |
| `tools/sim` | keep, extend with protocol replay (M1/M2) |
| BENCH (`homebot-bot.ino` `bench_task`) | keep; update screen list to cards |

## Target code layout (end of M5)

```
src/
  ui.cpp / ui.h            bootstrap, data cache (snapshot, MacStats, agents), ui_on_* callbacks, timers
  deck.cpp / deck.h        deck manager: card list, current card, lock, dots, gesture routing
  card.h                   the Card interface (below)
  gesture.cpp / .h         touch_hook state machine moved out of ui.cpp
  wheel.cpp / .h           scene wheel
  popin.cpp / .h           Pumpkin pop-in layer (on lv_layer_top)
  widgets.cpp / .h         mk_label, mk_chip, mk_round_btn, BigNum, Dial, toast (moved from ui.cpp)
  ctx_types.h              Context, Agents, extended MacStats structs (no Arduino deps)
  companion_msg.cpp / .h   JSON line -> structs, used by companion.cpp and the simulator
  cards/
    orbit.cpp  crew.cpp  film.cpp (from movie.cpp)  music.cpp  build.cpp
    meet.cpp  morning.cpp  night.cpp  room.cpp
```

Arduino compiles `src/` recursively, so `src/cards/` needs no build change. The simulator
Makefile (`tools/sim/Makefile`) lists sources explicitly: add each new file there.

```cpp
// card.h
struct Card {
  const char *id;                          // "orbit", "crew", "film", ...
  lv_color_t accent;
  void (*build)(lv_obj_t *parent);         // once, at boot; parent is a full-screen container
  void (*show)(bool on);                   // became / stopped being the visible card
  void (*tap)(lv_point_t p);               // main action (p in screen coords)
  void (*twist)(int steps, float deg);     // rim drag; steps = 45° notches for stepped dials
  bool (*twist_grab)(lv_point_t p);        // true if a press here starts a rim drag
  void (*render)();                        // data changed; redraw what's needed
};
```

---

## M1 Companion: context engine, stats, agents, usage, protocol, fake-data CLI

**Goal.** The companion produces everything the v2 board needs, testable without the board.

**Files** (all in `homebot-companion/`):
- `companion.py`: keep the Hub; wire in the new modules; extend `sys`; add `context`, `agents`,
  `event` broadcasts; handle `focus_session`, `lock`, `seen` from boards; start the hook HTTP listener.
- new `stats.py`: `SysStats` moved here and extended (net, GB values, top processes).
- new `signals.py`: front app, idle seconds, mic in use, Spotify state, calendar (stub).
- new `agents.py`: Claude Code session registry + usage reader.
- new `context.py`: the rules engine (pure function of inputs + time, plus hold/lock state).
- new `hookserver.py`: 127.0.0.1 HTTP listener (`POST /claude`, `POST /build`, `GET /state`).
- new `bin/hb-claude-hook` (reads hook JSON on stdin, POSTs it), `bin/hb-notify` (build events).
- new `fake_context.py`: CLI fake-data simulator (below).
- `test_companion.py` → split into `tests/test_hub.py`, `tests/test_context.py`, `tests/test_agents.py`, `tests/test_stats.py`.
- `Makefile`: `install` copies `*.py`, `bin/`; `test` runs `python -m unittest discover tests`.
- `env.example`: `COMPANION_HOOK_PORT=8346`, `COMPANION_HOOK_TOKEN=`, `STATS_S=2`; `install` generates the hook token like the others.
- `README.md`, `AGENTS.md`: document the above.

**Protocol touched.** `sys` (extended), `context`, `agents`, `event` (hub→board); `focus_session`,
`lock`, `seen` (board→hub); hook HTTP. Exact fields: PROTOCOL.md.

**Tasks.**
1. Move `SysStats` to `stats.py` unchanged; run tests.
2. Add to `sample()`: `ram_gb`/`ram_total_gb` (`sysctl hw.memsize` + `vm_stat` pages), `disk_free_gb`
   (`shutil.disk_usage("/System/Volumes/Data")`), `net_down`/`net_up` (delta of `netstat -ib`
   bytes on the default interface ÷ interval), `top_cpu`/`top_ram` (`ps -Aceo pcpu,rss,comm`, group by
   app name, top 3). Keep the call cost < 100 ms; sample every `STATS_S` (2 s) only while a board is connected.
3. `signals.py`: `front_app()` via ctypes NSWorkspace `frontmostApplication.localizedName` (same
   pattern as the thermal reader) with `lsappinfo` fallback; `idle_s()` from `ioreg -c IOHIDSystem`
   HIDIdleTime; `mic_in_use()` via CoreAudio `kAudioDevicePropertyDeviceIsRunningSomewhere` on the
   default input device (ctypes), returning None if unavailable; `spotify()` via `osascript`
   (only if Spotify is running, never launch it); `calendar_now()` stub returning None (open question 2).
   Poll every 2 s on a thread executor so the asyncio loop never blocks.
4. `agents.py`: registry keyed by `session_id`. Map hook events to state:
   SessionStart → working; UserPromptSubmit → working (task = first 60 chars of the prompt? **no**:
   keep prompts off the board; task = repo name + "working"); PreToolUse → working, step = `tool_name`
   (+ file basename for Edit/Write, command's first word for Bash); Notification → waiting
   (text = hook `message`, e.g. "Claude needs your permission to use Bash"); Stop → done;
   SessionEnd → remove. `error` when a Stop follows a failed tool (if detectable) else unused.
   Repo = basename of `cwd`. Expire sessions with no event for 2 h. Max 4 sent, newest first.
5. Usage reader: scan `~/.claude/projects/**/*.jsonl` for assistant messages with `usage` in the
   last 5 h (ccusage-style "session block"), sum tokens, `resets_in_min` = block start + 5 h − now.
   `pct` needs a limit: use the max block total seen in history as 100% (ccusage's approach) and
   label it as an estimate. Read incrementally (remember file offsets); run every 60 s.
6. `hookserver.py`: asyncio HTTP (stdlib `asyncio.start_server` + minimal parsing, or
   `http.server` on a thread), bound to 127.0.0.1 only, `X-Hook-Token` checked with
   `secrets.compare_digest`, body ≤ 64 KB, respond 204 fast. The hook must never slow Claude Code:
   `hb-claude-hook` uses a 1 s timeout and always exits 0.
7. `context.py`: `decide(inputs, now, state) -> (face, payload, pin)` implementing DESIGN §3 in
   order, with: 5 s hold before switching (immediate for film and agent-waiting), lock from the
   board (`lock` message) honoured until unlocked, morning brief once per day until `seen`.
   Coding apps list and Meet/Zoom list as constants. Night = 23:00-06:00 local or idle > 600 s at night.
   Day progress for Orbit's outer ring when nothing else = minutes since midnight / 1440.
8. Events: emit `event` on transitions (agent→waiting, agent→done, build done/fail, CPU > 92% for
   60 s or therm ≥ 2, RAM > 90%, film ended (np playing→idle near the end), usage crossing 80%,
   focus 50 min = same coding app in front for 50 min). Rate limit: one per 120 s except
   `agent_waiting`; suppress all but `agent_waiting` and `door` while face = meet. `door` comes from
   HomeBot (not available to the companion today; leave to the board's HomeBot poll, see M5).
9. `focus_session`: look up the session's cwd; bring its app forward with `open -a` /
   `osascript 'tell application "…" to activate'` for the terminal that owns it (Terminal, iTerm,
   VS Code, Cursor, or the Claude desktop app). Best effort; log what it did. **No keystrokes, no approvals.**
10. `fake_context.py`: acts as a companion on a chosen port (default 8347) with the board token from
    `.env`, and plays scenarios from a small script format, e.g.
    `python3 fake_context.py --port 8347 --scenario scenarios/agents.txt` with lines like
    `0 sys cpu=34 ram=61` / `3 context face=crew` / `5 agents a1:homebot-bot:working:Editing ui.cpp a2:cinema:waiting` / `8 event kind=agent_waiting text="cinema wants to run npm install"`.
    Also `--print` to only print the JSON lines (used by the board simulator in M2).
    Ship scenarios: `orbit.txt`, `agents.txt`, `film.txt`, `build.txt`, `meeting.txt`, `night.txt`, `day.txt` (a whole day in 2 minutes).

**Risks.** CoreAudio via ctypes is fiddly (fallback None, Meeting then relies on calendar/front app).
Usage % is an estimate. NSWorkspace from a launchd agent needs the user session (it is a
LaunchAgent, so fine). Hooks run for every tool call: the script must be fast.

**Done when.** `make -C homebot-companion test` passes with new tests for each rule in §3 (fake
clock), hold/lock behaviour, the agents state machine (fed with recorded hook JSON samples, no real
Claude needed), usage maths, and the extended `sys` sample shape. `fake_context.py --print
--scenario day.txt` prints the expected lines. Running the real companion locally on another port
(`COMPANION_PORT=8399 python3 companion.py`) logs sensible `context` decisions as you switch apps.
**Do not** replace the installed companion or install hooks in this milestone without Kanak's OK.

**Verify.** Unit tests; `curl -H "X-Hook-Token: …" -d @sample_notification.json 127.0.0.1:8346/claude`
then `GET /state`; watch the log.

---

## M2 Board: deck framework + Orbit face

**Goal.** The board boots into Orbit with live `sys` data, swipes through a deck, and the v1
gesture/touch quality is intact. Pumpkin is no longer on screen at boot.

**Files.**
- new `src/ctx_types.h`: `MacStats` extended (`ram_gb`, `ram_total_gb`, `disk_free_gb`, `net_down`,
  `net_up`, `top_cpu[3]`, `top_ram[3]` as `{char name[20]; float v;}`), `Context {char face[10], app[24], line[48]; float progress; uint32_t accent; bool pin;}`.
  Keep `companion_types.h` for `NowPlaying`, include the new header from it.
- new `src/companion_msg.cpp/.h`: `bool companion_parse(const char *line, CompanionSink &sink)`
  with callbacks for each message type; `companion.cpp` calls it; no Arduino includes.
- new `src/card.h`, `src/deck.cpp/.h`, `src/gesture.cpp/.h`, `src/widgets.cpp/.h`, `src/cards/orbit.cpp`, `src/cards/room.cpp` (moved Lights & air).
- `src/ui.cpp`: shrink to bootstrap + data + callbacks; remove Home/collar/overlays/Mac/Clock.
- `src/companion.cpp`: send `lock`; handle `context` → `ui_on_context`; bump `HB_FW` to `homebot-bot ui-v2 1`.
- `src/ui.h`: add `ui_on_context`, `ui_on_agents`, `ui_on_event`; bench API by card id.
- `homebot-bot.ino`: bench steps through deck cards.
- `tools/sim/sim.cpp`, `tools/sim/Makefile`: add sources; add `feed(const char *json_line)` that calls
  `companion_parse`; add a `--scenario file` mode that reads `fake_context.py --print` output with
  timestamps and renders PNGs at marked points.
- `README.md` "The UI" section rewritten for v2 when this lands.

**Tasks.**
1. Extract widgets and the gesture hook from ui.cpp without behaviour change; build + sim, same PNGs.
2. Parser split (`companion_msg.cpp`); add `context` handling; sim feeds a `sys` line.
3. Deck: an array of `Card*`; container per card (full-screen, black, hidden unless current);
   switching = hide/show in one frame (v1 measured fades at ~100 ms/frame, so no fade; a 2-frame
   slide may be tried later). Dots at the bottom (y ≈ 430): current 22×8 px pill, others 8×8, accent colour.
   Deck contents from the latest `context`: `[context card, orbit, room]` (just `[orbit, room]` when
   the context is orbit). Manual swipe sets `s_manual_until = now + 60 s`; context changes are
   applied only after it expires, unless `pin`. Swipe down toggles lock (send `lock`), shows a small lock glyph.
4. Gestures (in `gesture.cpp`, from `touch_hook`): keep TAP_SLOP 12, SWIPE 40, HOLD 480 ms,
   cancel handling. Rim drag starts when the press is at r ≥ 160 and the card's `twist_grab` agrees
   (Room/Music keep v1's "near the knob" rule so bezel swipes don't change values). Swipe left/right →
   deck next/prev; down → lock; up → Room sheet (Room card shown as an overlay with a "swipe to close").
   Hold → wheel (on every card except while a rim drag is active).
5. Orbit card (`cards/orbit.cpp`): one custom-draw object for the 4 rings + outer context ring
   using `fast_ring_draw` (outer radii 207/179/151/123 for 22 px rings at centre-lines 196/168/140/112;
   context ring outer 226, width 8). Opacity 255 focused / 97 (38%) others. Centre labels: app
   (accent, hb_inter_16), line (hb_inter_16, #a59d97), big value (`hb_clock_96` digits + unit, or
   a smaller digits font if 96 is too big for the 200 px centre: check in the sim), label + detail,
   4 lens dots. Twist: accumulate angle, ±45° = next/prev metric. Tap centre: toggle top-3 list from
   `top_cpu`/`top_ram` (Disk shows free GB, Net shows down/up). Invalidate only changed ring arcs
   (`invalidate_arc` from v1) when a value moves, so a 2 s update stays a partial redraw.
   Values animate toward the target over ~600 ms with a 30-50 ms timer, only redrawing the arc delta.
6. Room card: move Lights & air code; same behaviour as v1.
7. Sim: renders `orbit_cpu`, `orbit_ram_detail`, `orbit_hot`, `orbit_ctx_build`, `deck_dots`,
   `room`, `room_drag`, `wheel`, plus the partial-refresh check on Orbit and the bezel-swipe
   no-command check on Room.

**Risks.** ui.cpp is 1700 lines with shared statics; extract in small commits and re-render the sim
after each. Big digit font in a 200 px centre may need a new size (`tools/fonts/make_fonts.py`).
Orbit redraw cost: 5 big rings full-screen ≈ 35-45 ms on top of the 32 ms floor; only full redraws
on card switch, partial otherwise.

**Done when.** Sim PNGs for Orbit/Room/wheel look like the mockup (compare with
`mockups/canvas/Orbit.dc.html` via the artifact link), 0 partial-refresh mismatches, bezel check
passes, `make build` succeeds with flash < 80%. On the board (only with Kanak's OK to flash): boots
to Orbit, `[perf]` idle ≤ 10 ms/frame avg, heap lowest ≥ 95 KB, swipes and hold work, no ghost actions.

**Verify.** `make -C tools/sim OUT=/tmp/homebot-sim`; `python3 ../homebot-companion/fake_context.py --print --scenario orbit.txt | sim --scenario -`; serial `[perf]` lines.

---

## M3 Crew card + Claude Code hooks installer

**Goal.** When Claude Code sessions run, the deck's context card is Crew; a waiting session pins
Crew and makes Pumpkin pop; tapping "Show it on my Mac" brings the session forward. Read-only.

**Files.**
- new `src/cards/crew.cpp`; `src/ctx_types.h` (`Agent {char id[40], repo[24], task[40], step[40]; uint8_t state; uint32_t since;}`, `Agents {Agent s[4]; int n; int usage_pct; int resets_min;}`).
- `src/companion_msg.cpp` (`agents`), `src/companion.cpp` (`companion_focus_session(id)`).
- new `homebot-companion/scripts/install_claude_hooks.py`: merges hook entries into
  `~/.claude/settings.json` (backup to `settings.json.pre-homebot-<date>` first, idempotent,
  `--dry-run` prints the diff, `--uninstall` removes only its own entries).
- `homebot-companion/README.md`: how to install/uninstall hooks.

**Tasks.**
1. Crew layout: slots N (233,108), E (358,233), S (233,358), W (108,233) for ≤ 4 blobs. A blob is a
   rounded body (60×56) + two eyes + badge, drawn with a custom draw callback (no sprites), colour =
   hash(repo) into a fixed palette (#f2994a #5fd4e6 #8be0a8 #b79cff #ffd166 #ff7aa8). States as in
   DESIGN §4: working bob (±4 px, 2 Hz), waiting halo + bounce, done 45% + closed eyes + ✓ (hide after
   10 min), error red badge. Animate only the blob areas (partial refresh), ≤ 15 fps.
2. Centre: count working ("3 agents working · 1 needs you") or the tapped agent's repo, task, step.
3. Rim: usage ring r 216, colour #d4a27f < 60, #ffd166 ≥ 60, #ff7a6a ≥ 80; caption
   "USAGE n% · RESETS 2H 10M" at the top. Hide when usage is unknown.
4. Tap a blob = select; tap the selected waiting blob or Pumpkin's bubble = `focus_session`. No other
   action exists on this card (no approve, no deny, no text input) — by design.
5. Installer: hooks for SessionStart, UserPromptSubmit, PreToolUse, Notification, Stop, SessionEnd,
   each `{"type":"command","command":"~/HomeServer/Apps/homebot-companion/bin/hb-claude-hook"}`.
   Do not run it for real without Kanak's OK; show him the `--dry-run` output.
6. Sim renders: `crew_4`, `crew_1`, `crew_waiting`, `crew_selected`, `crew_usage_hot`, `crew_none` (falls back to Orbit).

**Risks.** Hook JSON fields differ by event; test with recorded samples. Bringing the exact session
forward is best effort (Claude desktop app sessions may only allow activating the app). Agents
running on another Mac are invisible (open question 1).

**Done when.** Companion tests cover the hook → agents mapping; sim PNGs match the Crew mockup;
with the fake scenario the context switches orbit → crew → crew pinned on waiting → orbit after
sessions end.

**Verify.** `fake_context.py --scenario agents.txt` against the sim; later, with hooks installed (OK
needed), run a real Claude Code session and watch `GET /state` and the board.

---

## M4 Context cards: Build, Film, Music, Meeting, Morning, Night, Room

**Goal.** Every face in DESIGN §4 exists and follows `context`.

**Files.** `src/cards/build.cpp`, `src/cards/film.cpp` (move `src/movie.cpp/.h` here, keep its
public API used by companion.cpp or adapt), `src/cards/music.cpp` (from v1 `md_*`),
`src/cards/meet.cpp`, `src/cards/morning.cpp`, `src/cards/night.cpp`, `src/cards/room.cpp` (done in M2).

**Tasks.**
1. **Build**: accent #b79cff; outer ring = `pct`; centre project, elapsed, "tests 41/42", changes,
   small CPU/RAM pills from `sys`, focus minutes. Green flash on done, red on fail (event-driven).
2. **Film**: restyle `movie.cpp` to the deck look (orange #f2994a seek ring r 216 12 px kept, ±10/+30,
   tap = play/pause, "1:12:05 left · ends 23:42", lights chip). Remove its own Pumpkin (pop-ins handle
   reactions); remove the "long-press leaves" rule (lock/swipe handle it). Keep pause → sleepy as a
   pop-in mood instead.
3. **Music**: disc (circle with a slowly rotating highlight, partial redraws only), title/artist,
   twist = volume (Dial, cyan #5fd4e6), tap = play/pause, swipe left/right is deck navigation (not tracks).
   Source: HomeBot media (v1) or companion `music` payload when Spotify is in front.
4. **Meeting**: accent #ff7aa8; elapsed timer (1 s partial updates of the digits only), title,
   "ends 15:30", mic/camera chips that show "unknown" when unknown (never guess), "3 notifications held".
5. **Morning**: accent #ffcf8a; temperature + forecast + air (HomeBot temperature/PM2.5 from the
   snapshot, forecast from payload if present), first event. Tap = dismiss (`seen`).
6. **Night/Away**: dim clock #5a4c6e on black, date, room temperature, next alarm if given; shift the
   clock by a few px each minute (burn-in); brightness via `board_set_brightness` (v1 `NIGHT_LEVEL 50`);
   any touch brightens for 10 s.
7. Sim renders for each card from the scenarios.

**Risks.** Meeting/Morning depend on open questions (calendar). Ship them with what's available and
hide missing fields.

**Done when.** `fake_context.py --scenario day.txt` drives the sim through every card with correct
PNGs; flash < 85%.

---

## M5 Pumpkin pop-in system

**Goal.** Pumpkin appears only for events, above any card, then leaves.

**Files.** new `src/popin.cpp/.h`; `src/face.cpp/.h` (decouple from the full-screen tile: a
`face_attach(parent, size)` or a pop-in mode); `src/cat.cpp/.h`; `tools/cat/make_cat.py`
(`POP_PX = 160` pack, or reuse the 210 px movie pack scaled in layout if flash is tight);
`src/ui.cpp` (HomeBot door/printer events → pop-ins, as v1's door reaction).

**Tasks.**
1. Pop-in container on `lv_layer_top()`: cat 160 px at x 153, sliding y 480 → 330 over ~450 ms with an
   overshoot ease (`lv_anim_path_overshoot`), bubble above (max 300 px wide, hb_inter_16, #f3ece5 on
   #1a1410 text), hide after 6 s or on tap; tap = go to `target` card (+ `focus_session` for agent events).
2. Mood from the event (`happy|surprised|worried`), gaze up at the bubble (`cat_set_gaze`).
3. Board-side rules too (hub also rate-limits): queue at most one pending pop-in; drop duplicates;
   no pop-ins on Night except alerts (door at night); held during Meeting except `agent_waiting`.
4. Sleep on Night: the Night card shows a small sleeping Pumpkin (static frame, no animation timer).
5. Keep v1 reactions that still make sense via pop-ins: door opened (from HomeBot snapshot), print
   finished, pet (tap the cat = happy).
6. Sim renders: `pop_agent_waiting`, `pop_build_done`, `pop_hot`, `pop_door` over Orbit and over Crew;
   partial-refresh check while the cat slides.

**Risks.** The cat renderer is a singleton (one attached cat): Night and pop-in must share it or
the renderer must allow two instances. Slide animation is a moving 160×160 region (~25 ms/frame worst
case); fine at 20-30 fps.

**Done when.** Pop-ins look right in the sim over every card, rate limits hold in tests, idle frame
cost unchanged when no pop-in is showing.

---

## M6 Cinema plugin wiring

**Goal.** Films played in the cinema app drive the Film card end to end.

**Needs Kanak's OK before installing** (`homebot-companion/scripts/enable_cinema_plugin.py`,
`make -C homebot-companion cinema-plugin`). Also needs his answer on which lights cinema dims
(`AMBIENCE_LIGHTS`) before turning `AMBIENCE=on`.

**Tasks.** Install the plugin (with OK); play a film; check `np`/`tick` reach the board and the
context goes to film immediately; check ±10/+30, seek, play/pause round-trip; `film_end` pop-in;
ambience dry-run log, then live only if Kanak says so.

**Done when.** A real film plays, the board shows Film within 1 s, controls work, film end
returns to the previous context.

---

## M7 Polish, perf, flash, hand test

**Tasks.**
1. BENCH build updated to step through all cards (tell Kanak before flashing: it moves by itself).
2. Perf targets: idle Orbit ≤ 10 ms/frame avg; card switch ≤ 70 ms; pop-in slide ≥ 20 fps; touch
   max gap 10 ms; internal heap lowest ≥ 95 KB; flash < 85%.
3. Touch: re-run `make flash TOUCHLOG=1` for 10 min untouched; 0 ghosts reaching the UI.
4. Update `README.md` ("The UI" section, gesture table, screens), `AGENTS.md` ("Where things stand"),
   `docs/ui-v2/DECISIONS.md`.
5. With Kanak's OK: replace the installed companion (back up first, say how to revert), install
   hooks, flash the normal build. Report with sim PNG paths and a hand-test list:
   swipe through the deck, lock/unlock, twist on Orbit/Music/Room/Film, hold for the wheel, a real
   Claude session waiting → pop-in → "Show it on my Mac", night dim, morning brief.

**Done when.** Kanak has tested it by hand and said it's good; then ask before merging to `main`.

---

## Cross-cutting checklists

Before every commit: `make build` (if firmware changed), `make -C tools/sim OUT=/tmp/homebot-sim`
(if UI changed, look at the PNGs, 0 mismatches), `make -C ../homebot-companion test` (if the
companion changed), `gitleaks git --pre-commit --staged --redact`.

Before every flash: Kanak's OK, sim PNGs reviewed, no BENCH flag unless announced.

Before touching live files (`~/HomeServer/Apps/homebot-companion`, `~/.claude/settings.json`):
Kanak's OK, a dated backup, and revert steps in the report.
