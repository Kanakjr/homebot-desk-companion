# UX review: Watch OS 2.1 on the live emulator (2026-12-19)

A test-engineer and UX pass over the round 466×466 board UI. Every finding below was **reproduced in
the live emulator** (`tools/sim/live.py`), which runs the real `src/ui.cpp`, the real LVGL and the real
companion protocol parser, through the board's 40 ms press filter. Re-run the whole pass with
`make -C tools/sim ux` after every UI change. The before/after screenshots are in `before/` and `after/`.

Scale used throughout: the active area is about 36.3 mm across, so **1 mm ≈ 12.8 px**. A fingertip
covers about 9 mm (115 px). A comfortable minimum target on a watch-sized screen is **7 mm (90 px)**.

## Result

| | Before | After this pass |
|---|---|---|
| UX checks failing (`ux_run.py`) | **27 / 35** | **16 / 38** (see note) |
| Static card (Pet) left untouched → home | 12.2 s | 60.2 s (measured) |
| Music while playing, left untouched → home | 12.2 s | still up at 9 min, home at 10.0 min (measured) |
| Film ends → | stuck on legacy v1 Pumpkin home, forever | v2 home (Mac + Chonk Cat) |
| Stray tap on the Macros tile | 100 % of the screen runs LOCK / SLEEP / … | only the drawn buttons (24 %) |
| Stray tap on the Room tile centre | runs a scene (lights) | nothing (the centre is information) |
| Tap a pop-in | dismisses it | opens its card (Crew) and tells the hub it was seen |
| "Agent waiting for input" pop-in | gone after 6 s | 45 s |
| Boot brightness before the hub syncs | 20 / 255 (dimmest) | 96 (default) |

Note: the suite grew during the pass, so the two counts don't compare check for check. The
"short drag" check moved from 100 px to 55 px, because 100 px (7.8 mm) is now treated as a deliberate
exit (an `info` line documents this choice). A 180 px "still exits" check, the 60 s / 10 min timing
checks and the 100 px info line were added. Of the 16 still failing, 3 are the single-tap scenes
(open item 8, which makes `make ux` exit 1), 10 are target sizes, 2 are redraw cost and 1 is the
orphaned screens.

The firmware still compiles (`arduino-cli`, ESP32-S3, 62 % flash), and the simulator's
partial-refresh check is still at 0 mismatches.

## Pass 3: apps, the BOOT button, Cinema skip intro, light colours

**5 of 70 checks fail**: the same five as in pass 2. Every new check passes (metered-only, the
apps, BOOT, flicks, colour capability, and a stale-draw check that compares a screen with a full
redraw).

### Gesture model: cards and apps

This copies the Galaxy Watch pattern: a hardware back key, plus swipe-in-from-the-edge as the
touch fallback, and an app keeps its swipes for itself. Here:

- **Cards** are glances: Crew, Tiles, Home controls. A swipe across a card goes home, as before.
- **Apps** are immersive: **Cinema** (movie mode), **Music**, and the new **Lights colour** page.
  Every swipe belongs to the app. There are two ways out, and both work in every app:
  - the **BOOT button** (GPIO0, the key that isn't RESET). A short press goes back one level;
    holding it 0.7 s goes home from anywhere. The 1.43 has no other usable key: RESET resets the
    chip, and the PWR key exists only on the 1.43C.
  - a **swipe in from the left rim**: start within 57 px (4.4 mm) of the left edge and move right.
    The same swipe starting mid-screen is the app's own gesture ("previous track").

| App | ← finger left | → finger right | ↑ finger up | ↓ finger down | tap |
|---|---|---|---|---|---|
| Cinema | −10 s | +30 s | subtitles on/off (the player's C key) | ring: volume ↔ progress | centre = play/pause; **SKIP INTRO** while a marker plays |
| Music | next track | previous track | volume +10 | volume −10 | as before |
| Lights colour | next sphere | previous sphere | previous light | next light | sphere = set it |

- **Double flicks** (`src/flick.{h,cpp}`, Arduino-free). Jerk the board along one axis, back, and
  again within 0.9 s. A single bump is ignored. Flicks only drive app actions and never switch
  hardware: in Cinema, up = skip and left/right = seek; in Music, left/right = track; in Colour,
  browse. The direction sign (`FLICK_SIGN`) and the threshold are untested on the real board, so
  they need tuning there.
- **Cinema skip intro.** The cinema `skip` plugin's markers (intro / recap / credits) travel in
  `np.seg`. While one plays, a 240 × 96 px (18.7 × 7.5 mm) **SKIP INTRO / SKIP RECAP** button covers
  the cat: the biggest target on the board. A tap seeks to the marker's end. On an episode, credits
  become **NEXT EPISODE**. A skipped marker doesn't come back.
- **Lights colour.** The palette button under the bulb (72 px, shown only for tunable bulbs) opens
  one big lit sphere per preset: Candle 2200 K, Warm 2700 K, Soft 3500 K, Neutral 4500 K,
  Daylight 6500 K, then red, amber, pink, purple, blue, teal and green. Colours appear only where
  HomeBot can do RGB (the WiZ lamp), and whites only for the Tapo bulb. The check "a whites-only bulb is
  never sent a colour" enforces it. Spheres are drawn as 14 offset discs, because LVGL 8 has no
  radial gradient.
- **Getting back into a film.** After BOOT or the edge swipe, the film plays on and the board shows
  home. A short BOOT press on home goes back into the Cinema app. A new film or a state change
  (pause/play) also brings it back.
- **Test harness fix.** `live.py`'s `/cmd` doesn't wait, so a screenshot taken right after
  `ff 1200` could catch an older frame. That's how one run seemed to show a half-drawn light card.
  `Emu.shot` and `frame_image` now sync on `state` first. New emulator commands: `button
  short|long|down|up`, `shake left|right|up|down`, `redraw`, and `dump` (visible labels with their
  boxes).
- **Desk and Workstation are read-only** (`HB_METERED_ONLY` in `config.h`, exact switch ids). Their
  rows show a bolt and the watts, but they have no control. `hb_set_power` also refuses them, so no
  other screen can switch them either.

| Cinema, intro playing | Light card | Colour: Table Lamp | Colour: Bedside (whites) |
|---|---|---|---|
| ![](after/09_movie_skip_intro.png) | ![](after/09_light_card_colour_btn.png) | ![](after/09_colour_red.png) | ![](after/09_colour_bedside.png) |

### Cinema took ~25 s to give the screen back

When the Cinema page closes, the `remote` plugin drops its SSE stream, but it keeps the target
`online` for 45 s with its last state, "playing". The companion bridge waited for `STALE_MS` (20 s)
plus a 5 s sweep. The bridge now drops a playing target after 12 s, sweeps every 2 s, and drops a
target at once if it reports `connected: false`. The real fix is one line in the cinema repo:
`remote` should report `connected` (or set `state: idle` on disconnect). The board itself leaves
movie mode on the first `idle`.

## Pass 2: scenes out, Home controls in, album-art themes

Following the owner's input: the scenes (WORK / MOVIE / SLEEP / AIR) weren't being used, and Pet
(PET / PLAY / BREW) was a gimmick. Both are gone. Swipe down from home is now an actionable
**Home controls** stack. **5 of 47 checks fail**: none are new, and none are critical.

| Card | Built from | Controls |
|---|---|---|
| one per light | every HomeBot `light.*` | drag the ring for brightness (one command on release), tap the bulb (7.8 mm) to switch |
| Plugs (3 per card, more cards if needed) | every `switch.*` | rows are 25 × 7 mm and show the watts; **press and hold** a row to switch it, because a plug can power a whole desk |
| Air | purifier, PM2.5, temperature, humidity | tap the purifier pill (7.5 mm) to cycle auto / silent / favorite |

- **Paging.** Inside the stack, finger down goes to the next card and finger up goes back. Up on the
  first card goes home. Opening the stack always lands on the first card (a light). The dots inside
  the ring show where you are.
- **Hold-to-confirm** (`src/hold_confirm.cpp`) is now on plug rows and the Macros tile (LOCK, SLEEP, …).
  A 600 ms ring fills in the middle and names what will happen ("DESK OFF"). Letting go early shows
  "Hold to confirm · …". Sliding more than 28 px, or any swipe, cancels it. That slide-to-cancel
  failed in pass 1, because a swipe stops LVGL's PRESSING events. `touch_hook` now cancels the hold
  itself.
- **Removed:** the Room card (`UI_LIGHTS`), the action wheel (`UI_CLOCK`), the v1 scene wheel and
  collar-arc taps on the legacy home, and Pixel Pet. The enum slots stay, so screen numbers don't
  shift, but `open_screen` refuses them. The Room *tile* is now read-only: the arcs label TEMP,
  HUMIDITY, AIR and HOME, and the companion's `room_homebot.py` plugin no longer sends scene labels.
- **Album-art themes.** The companion reads Spotify's `artwork url`, fetches it (Spotify's CDN only),
  shrinks it to 32 × 32 with `sips`, and picks the most common vivid hue, lifted for AMOLED. It sends
  `{"t":"theme","accent":"#rrggbb","accent2":"#rrggbb"}`, or `accent: null` to reset, on a new cover
  and to boards that connect. The board recolours the Music ring, play button, source icon, caption
  and the EQ (alternating the two colours). Fixtures `theme_warm` and `theme_reset` in `live.py`.
- Music prev/next now hit at 7.2 mm and play at 7.2 mm, edge to edge with no overlap.

| Light | Plugs | Air | Holding a plug | Music, warm cover |
|---|---|---|---|---|
| ![](after/08_controls_light.png) | ![](after/08_controls_plugs.png) | ![](after/08_controls_air.png) | ![](after/07b_hold_ring.png) | ![](after/08b_music_theme_warm.png) |

Fixed on 2026-12-21, so the suite now has no findings: the source chip has a 7 mm tall touch box
(the pill looks the same), the three Crew rows are 7 mm tall and sit edge to edge, and the EQ repaints
only the blocks that change (Music's idle redraw went from 4.5 full screens per second to 0.1).

## Navigation as it actually behaves

![swipes from home](before/01_swipe_right.png)

From home (Mac + Stepped Chonk Cat):

| Finger moves | Opens |
|---|---|
| left → right | MUSIC |
| right → left | TILES (Room, Pulse, Git, Macros, + Add tile) |
| bottom → top | CREW |
| top → bottom | HOME CONTROLS (pass 2; was PET) |

In `ui.cpp` the comment on `dx < 0` says "SWIPE RIGHT" while the finger moves left. Name gestures
by the finger's direction to avoid that confusion. The emulator's buttons do.

## Findings

Severity: **critical** = a user loses what they were doing, or the house or Mac changes without
meaning to; **major** = frustrating or error-prone; **minor** = polish.

### Fixed in this pass

1. **critical · Cards fall back to home after 12 s.** `OVERLAY_RETURN_MS 12000` sent every card
   home after 12 s without a touch, including Music with Spotify playing (the reported case),
   Crew with an agent waiting, and the tile you just paged to.
   *Fix:* `overlay_dwell_ms()` makes the dwell time depend on the card:

   | Card | Stays without a touch |
   |---|---|
   | Music while something plays | 10 min (`HB_LIVE_RETURN_MS`), then home to protect the AMOLED |
   | Crew while an agent works or waits | 10 min |
   | Any other card (tiles, pet, idle music) | 60 s (`HB_FACE_RETURN_MS`, which existed but was unused) |
   | Legacy v1 Pumpkin home | 3 s, then v2 home |

   Before / after, Music after 30 s idle: `before/02_music_after_30s.png` (home) → `after/02_music_after_30s.png` (still Music).

2. **critical · Ending a film strands the board on the old v1 home.** Movie mode calls
   `close_to_home()`, which leaves `s_screen = UI_HOME`: the Pumpkin cat with collar arcs, the old
   swipe map, and the scene wheel on long-press. `UI_HOME` was excluded from auto-return, so it stayed
   until someone swiped. *Fix:* when the film ends, go to `UI_MAC`. There is also a 3 s safety net.
   See `before/06_after_movie.png` vs `after/06_after_movie.png`.

3. **critical · Whole-screen action dials.** The Room tile, the Room card, the action wheel and the
   Macros tile turned *any* tap into a command by angle alone, including taps in the centre. On
   Macros that meant LOCK, MUTE, DND, SHOT or SLEEP on the Mac, from a brush of the finger. The tap
   maps `before/07_tapmap_tile_macros.png` and `before/07_tapmap_tile_room.png` show it: every
   colour is a command. *Fix:* Macros only fire inside the drawn button (±16 px slop). Room and
   action dials ignore the inner 120 px, where the temperature and air info sit.

4. **major · Wobbles and near-misses count as "go home".** Any movement over 40 px (3 mm) on a
   card was an exit swipe. A volume drag that started just off the knob also dumped you home.
   *Fix:* leaving a card needs 72 px (5.6 mm). On Music, a drag that starts on the ring and runs
   along it is treated as a missed knob grab. A bezel swipe across the screen still goes home, as
   the old tests expect.

5. **major · Pop-ins don't lead anywhere.** Tapping "homebot-bot wants to run Bash" only dismissed
   it, and it vanished after 6 s even though it waits on you. *Fix:* a tap opens the event's
   `target` card (crew / music / tiles / pet) and sends `seen` to the hub. `agent_waiting` stays
   45 s (measured); `build_fail` and `hot` stay 15 s; everything else stays 6 s. The board still never approves
   anything (safety rule 3).

6. **major · Boot brightness.** `static MacStats s_mac = {-1, -1, -1, -1}` left the fifth field,
   `bright`, at 0. Until the first hub `sys` message carrying `bright`, the panel ran at its minimum
   (20), not `DEFAULT_BRIGHT` (96). If MonitorControl can't be read, it stayed there. *Fix:* initialise
   it to -1.

7. **major · Tiny targets.** Music prev/next were 4.4 mm and the Pet buttons 6.2 × 3.1 mm.
   *Fix:* extended hit areas (`lv_obj_set_ext_click_area`, with no visual change on Music). Prev/next
   are now 6.9 mm; the Pet buttons are drawn at 88 × 52 and hit at 7.5 × 4.7 mm.

### Still open (recommendations)

8. **Resolved in pass 2** (scenes removed; plugs and macros take a hold). **critical (design) · One tap runs a whole-house scene.** Even with the dead centre, a single
   tap on the rim of Room runs Movie, Sleep or Work, and that changes several lights at once with no
   undo. On a 36 mm screen that gets brushed while reaching for the desk, scenes and the LOCK and
   SLEEP macros should take **press-and-hold to confirm** (about 450 ms, with the ring filling up),
   like the v1 scene wheel. Harmless toggles can stay single-tap. (`tap map … room/actions: 68 %`.)

9. **major · The pop-in covers the bottom controls.** The pop-in card sits at the bottom
   (`LV_ALIGN_BOTTOM_MID`, 340 × 118), right over the Pet buttons (`before/05_popin_over_pet.png`),
   and a tap there now opens Crew instead. Suggestions: move it to the top band on cards that have
   bottom controls, or make it a slim 40 px pill. Don't show it in movie mode; queue it.

10. **Resolved in pass 2** (Room card, action wheel and scene wheel deleted). **major · Dead screens and two navigation maps.** `UI_LIGHTS` (Room card), `UI_CLOCK` (action
    wheel) and `UI_HOME` (v1 Pumpkin, collar and scene wheel) are no longer reachable by swipe. Only
    movie mode ever reached `UI_HOME`. The Room *tile* duplicates the Room card. Delete them, or put
    them behind one documented path. That would also free flash and remove the second gesture map
    in `touch_hook`.

11. **major · Inconsistent exit gestures.** On Tiles a horizontal swipe pages and a vertical one
    exits. On every other card *any* direction exits. A clearer rule: **swipe in the opposite
    direction to the one that opened the card** goes home (Music opened by swiping right closes by
    swiping left). Swipes along any other axis stay available for in-card use later, such as
    scrolling Crew when there are more than 3 sessions.

12. **minor · Music and Pet redraw about 4 full screens a second at idle.** The emulator measured
    866 and 975 kpx/s, versus 250 kpx/s on Mac. On the board a full frame costs 40–65 ms of QSPI time,
    so these screens spend about 15–25 % of every second pushing pixels. `watch_pet_tick()` and the EQ
    invalidate their whole full-screen canvas; invalidate only the bars, ball and cat rectangles.

13. **Resolved in pass 2** (Pet replaced by Home controls). **minor · Pet is a toy with fake data.** "BUDDY LVL 7" and the XP ring are hard-coded, and the
    buttons don't send anything. Either tie XP to something real, such as focus time or commits from
    the git tile, or demote Pet so it doesn't take up one of only four swipe slots.

14. **minor · Labels.** The Room tile shows the mode name twice ("WORK" at the rim and "WORK" in the
    middle). The Spotify chip is a 9.5 × 3.6 mm target. The Pulse tile's process names arrive
    cut mid-word from the hub (a hard 14-character slice): truncate in `plugins/sys_pulse.py` with
    an ellipsis or a smarter short name.

15. **minor · Crew rows** are 24 × 5.1 mm, wide enough to hit but short. That's fine for three
    sessions; past three, the list needs scrolling (see 11).

16. **process · The simulator couldn't be built from git.** The root `.gitignore` ignores `tools/`,
    so `tools/sim/stubs/Arduino.h`, `tools/sim/render.py`, `tools/cat/make_cat.py` and
    `tools/fonts/make_fonts.py` were never committed. A fresh clone can't run the sim, and
    `make build` stops with "No rule to make target tools/cat/make_cat.py", because
    `src/cat_pack.h` depends on it (verified with `make -n build` in a clean worktree). This pass adds
    the sim files with `git add -f`. `tools/cat/` and `tools/fonts/` need the same treatment (they
    live in the original checkout), or a narrower ignore rule.

17. **Resolved in pass 2** (the v1 checks were trimmed; it now drives the Home controls stack). **process · The old `sim.cpp` script expects the v1 map.** It prints "BAD" for "tap right arc"
    and "after 12.6 s idle". Those are stale assertions, not regressions. `ux_run.py` now covers the
    v2 map; trim the v1 section of `sim.cpp` once the dead screens go (10).

## System design notes

- **Wire-level parity.** `companion.cpp`'s JSON handling moved into `src/companion_proto.cpp`
  (Arduino-free). The firmware and the emulator now share one parser, so the emulator tests the
  protocol the board really runs. The HomeBot REST parsing in `homebot_api.cpp` is still coupled to
  `HTTPClient`; splitting out `parse_entities(const char *json, HbSnapshot&)` the same way would let
  the emulator use real HomeBot data too (read-only).
- **Optimistic UI.** Lights and scenes update before HomeBot confirms (by design). Combined with
  single-tap scenes (8), a mis-tap is applied instantly and silently. A short toast with an undo
  action ("Movie scene · tap to undo", 4 s) would make mistakes cheap.
- **Burn-in versus dwell.** 10 minutes is the cap for a live card. If you want Music to stay for a
  whole album, shift its static parts (title, buttons) by a few pixels every minute instead of
  sending the user home.

## How to run it

```bash
# live emulator in the browser (http://127.0.0.1:8470), mock data + optional real hub
python3 tools/sim/live.py --fixtures
python3 tools/sim/live.py --hub 127.0.0.1:8345          # real companion, token from secrets.h

# the test phase: a private offline emulator, the full pass, screenshots + tap maps + checks
# -> build/ux/report.md; exits 1 if any critical check fails
make -C tools/sim ux
```

To point `ux_run.py --url` at an emulator you started yourself, start that one **without** `--hub`:
live hub traffic overwrites the fixtures the checks rely on.

In the page you can drag to swipe, click to tap, and hold to long-press; arrow keys swipe. **Finger
9 mm** shows a fingertip-sized cursor. **Real size** shows the screen at about 36 mm. **Tap targets**
outlines every LVGL click target and turns red under 7 mm. **Tap map** taps every 10 px of the
current card and colours each region by what it did. FX lines in the log are what the board would
send: HomeBot calls are only logged, never sent. Board→hub messages are forwarded only for harmless
types (cmd, seen, lock) unless you pass `--allow-actions`.
