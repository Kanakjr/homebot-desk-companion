# HomeBot Bot

A round touch remote and AI assistant for HomeBot, running on the Waveshare
ESP32-S3-Touch-AMOLED-1.43 (466x466 AMOLED, FT3168 touch, 8 MB PSRAM, 16 MB flash).
It joins Wi-Fi, talks to the HomeBot core API on the Mac mini, and gives you lights,
devices, scenes and a text-driven assistant on a watch-style UI.

Status: running on the board (flashed 2026-11-19; Pumpkin home screen 2026-12-17).

**Working on this code?** Start with [AGENTS.md](AGENTS.md) (hardware, commands, conventions,
safety rules). The next UI, **v2: Context deck + Orbit + Crew** (chosen 2026-12-18, not built yet),
is specified in [docs/ui-v2/](docs/ui-v2/): [DESIGN](docs/ui-v2/DESIGN.md),
[PLAN](docs/ui-v2/PLAN.md), [PROTOCOL](docs/ui-v2/PROTOCOL.md), [DECISIONS](docs/ui-v2/DECISIONS.md),
[mockups](docs/ui-v2/mockups/). Renders of the current (v1) UI: [docs/ui-v1/screens/](docs/ui-v1/screens/).

## The UI

Pumpkin is the home screen. There are no pages to scroll through: you pull a screen in from
an edge, and it goes back to Pumpkin on its own.

```
                 swipe down: Clock & news
 swipe right:          Pumpkin            swipe left:
 Lights & air     (tap = pet, hold =      Music
                    scene wheel)
                 swipe up: Mac rings
```

| Screen | What it does | HomeBot API |
|---|---|---|
| **Home** | Pumpkin (364 px, centred slightly low), the time at the top, and a **collar** of thin rim arcs: left amber while lights are on (length = average brightness), right cyan while music plays, bottom green when the Mac is healthy / red when it runs hot, top pale when something happened (door opened, print finished). Tap an arc to open its screen. Tap Pumpkin to pet him | `GET /api/entities` |
| **Lights & air** (swipe right) | 300° amber dial = brightness of the selected light (drag the ring), chips to pick the light, big percent, bulb on/off button, purifier chip "Air 12 · Auto" (tap cycles auto / silent / favorite) | `/light`, `/climate` |
| **Music** (swipe left) | Cyan dial = volume, source chip (tap to switch players), title, artist, previous / play-pause / next | `/action` |
| **Mac rings** (swipe up) | CPU, RAM, disk and thermal state as four rings, a verdict ("All good", "Running hot", "Disk nearly full", "Memory is tight"), and a big number; tap the centre for the next metric | the HomeBot Companion's `sys` messages |
| **Clock & news** (swipe down) | Date, big clock, temperature / humidity / air, power now, print progress ring while printing, and the latest event ("Door opened · 2 min ago" or "All quiet at home") | `GET /api/entities` |
| **Scene wheel** (hold Pumpkin ~0.5 s) | Five segments: Movie, Chill, Focus, Sleep, All off. Slide to one (it turns orange, Pumpkin dims and looks at it), let go to run it; let go in the middle to cancel. Uses a HomeBot scene or skill whose name matches (e.g. Sleep runs "Good Night"), otherwise sets the lights directly (Movie 10%, Chill 40%, Focus 100%, Sleep off). All off turns off lights and plugs; the purifier stays on | `/api/scenes`, `/api/skills`, `/light` |

On any overlay, any swipe goes back to Pumpkin, and so does 12 s without a touch. A swipe that
starts on a button never presses it. The screen stays on; from 23:00 to 06:00 it dims after a
minute and Pumpkin sleeps until you touch him. Pumpkin is worried and looks down while the Mac
runs hot (thermal state serious, or CPU over 92% for 15 s), and looks up when the door opens.

Gestures are read in one place (`touch_hook` in `src/ui.cpp`), a wrapper around the touch
driver's read callback, so it sees every sample before LVGL does.

How controls stay fast and correct:
- Taps update the screen immediately (optimistic state) and send an explicit target state
  (on/off, brightness), never a blind toggle.
- Commands jump the network queue ahead of polling. Chat and skill runs use a separate task,
  so a slow LLM reply never delays a light.
- While a command is in flight, and for 3 s after it succeeds, polled state for that device is
  ignored so the UI can't flip back. If the command fails, the real state is restored with a toast.

Look and feel: true-black AMOLED background, Inter text, Material icons, one accent colour
per page (amber lights, cyan devices, green scenes, purple assistant), press animations, and
a toast for results. The screen dims after 30 s and goes black after 90 s. Picking the board up
wakes it, laying it face down turns the screen off (QMI8658 accelerometer), and a touch that
wakes a black screen is swallowed so it can't press a button.

Design references: Wear OS tiles (bezel-hugging progress rings, one main action per screen),
watchOS Smart Stack and Live Activities (one glanceable "what matters now" item), and Home
Assistant round knob panels.

## The Face

`src/face.cpp` draws the face procedurally into one LVGL object, in the spirit of FluxGarage
RoboEyes: rounded-rect eyes with a two-ring glow, black eyelid shapes cut over them for the
moods (true black is "off" on the AMOLED), spring-smoothed shape changes, and only the changed
part of the screen redrawn each frame (three small dirty regions, checked pixel-exact against a
full redraw in the simulator). The animation timer pauses whenever the Face isn't showing.

**Moods:** neutral, happy (`^ ^` arches + smile), sleepy (heavy lids), worried (sad slant, blue tint),
surprised (wide eyes, `o` mouth), curious (one eye big, one squinting), love (pink heart eyes, blush),
dizzy (spinning spirals), asleep (closed `U` eyes with floating z's).

**Living idle:** random blinks (sometimes double), little saccades, gentle breathing, and every
10-20 s of quiet an idle act: look around, a curious squint, a yawn, a happy wiggle.

**Interacting with it**

| You do | It does |
|---|---|
| Tap | Happy "pet" bounce with blush |
| Tap 3 times quickly | Heart eyes |
| Touch and hold still, or drag your finger | Eyes follow your finger |
| Press and hold | Opens the **scene wheel** (see The UI) |
| Tilt the board | Eyes look toward the tilt, then settle back to centre after a few seconds |
| Shake it (3+ quick jolts) | Dizzy spirals; one hard bump = surprised |
| Lay it face down | Eyes close, screen goes off; pick it up and it wakes with a stretch and a blink |
| Leave it alone | Drowsy at 60 s (dimmed), screen off at 5 min (control pages keep 30 s / 90 s) |

**House moods** (from the entity poll; reactions fire on a *change*, never on the first poll after boot):

| HomeBot state | Face |
|---|---|
| A door sensor goes open | Surprised + "Oh! The door opened" |
| A light turns on | Happy wiggle + "Lights on!" |
| PM2.5 rises above 75 | Worried while it stays high + "Air is poor" bubble; "Air is clean again" when it drops |
| HomeBot or Wi-Fi offline | Worried + the status in a bubble; "Back online" when it returns |
| 23:00-06:00 (NTP time) | Sleepy; asleep with z's when the screen dims |
| Sleep on the scene wheel (or a Good Night skill run from the bot) | Yawn + "Good night!", sleepy until 06:00 |
| HomeBot chat reply, toasts | Shown in a speech bubble under the eyes, mouth "talking" |

Good Night is only noticed when the bot itself runs it (HomeBot doesn't publish scene runs in
`/api/entities`). Bubbles are plain ASCII plus `° · …` (the Inter font subset); other characters
are dropped, and long replies are cut to about two lines.

**Tuning** (top of `src/face.cpp`): `FACE_TILT_SWAP_XY`, `FACE_TILT_X_SIGN`, `FACE_TILT_Y_SIGN` map
the IMU to the rotated screen (flip a sign if the eyes look the wrong way), `FACE_SHAKE_JOLT`,
`FACE_PM25_BAD`, `FACE_NIGHT_START/END`, `EYE_SCALE`. Screen timeouts on the Face page are
`HB_FACE_DIM_MS` / `HB_FACE_OFF_MS` in `src/config.h`. The serial log prints
`[face] N fps, M ms/frame` every 5 s while the face is on screen.

## The movie-night cat (HB_CAT, on by default)

With `HB_CAT=1` the Face page shows Pumpkin, a chubby orange tabby, full screen instead of the
eyes. `face.cpp` is still the brain (moods, reactions, blinks, gaze), and `src/cat.cpp` is the body:

- **Art:** `tools/cat/make_cat.py` builds each frame as SVG and renders it with resvg (`uv` fetches
  resvg-py, Pillow and numpy). It writes `src/cat_pack.h` (generated by `make`, git-ignored) with
  two packs: 466 px for the Face page and 280 px for movie mode. Clips: idle, blink, earL, earR,
  happy (^^ eyes and two hops) and sleep (closed eyes, floating z's), at 15 fps.
- **Packing:** 8-bit palette, run-length rows, key frame plus delta frames: 489 KB + 277 KB for
  94 frames each.
- **Playback:** each frame is decoded once (2-3 ms, 8 ms for a full-screen key frame) into an index
  buffer in PSRAM, and only the pixels that changed are redrawn. The pupils are drawn live on top
  (anti-aliased ovals with a highlight), so the cat follows touch and tilt.
- **Reactions:** pet, love and cheer play happy; surprise, curious, worry and dizzy flick a random
  ear; yawn and wake blink. Asleep switches the loop to sleep.
- **Measured on the board:** 15 fps, 2-4 ms render and flush per frame, internal heap ~119 KB free.

Replacing the art means changing `make_cat.py`, or feeding it frames from another tool.

## Movie mode

When the cinema player starts a film, the board shows a full-screen movie view. The data comes
from the **HomeBot Companion** on the Mac (`../homebot-companion`); `src/companion.cpp` keeps a TCP
link to it.

| Part | What it does |
|---|---|
| Bezel ring | Progress in Pumpkin orange. Drag it from the knob to seek; "Jump to 1:12:05" shows while you drag |
| Centre (the cat) | Tap to play or pause. Long-press to leave movie mode until playback changes |
| ‹ / › | Back 10 s, forward 30 s |
| Volume chip | Turns the ring into a volume ring for a few seconds |
| "MOVIE · LIGHTS DIMMED" caption | Tap to cycle the room-light preset (Dim, Low, Up, Off) through the companion |
| Bottom | Title (and episode), "ends 23:42 · 1:12:05 left" |
| Paused | Pumpkin dozes off; tap him to play again |
| Last 2.5 min of an episode | A "Next episode" chip |

Setup: `make install` in `../homebot-companion`, then `make secrets` here. That copies
`COMPANION_TOKEN` into `secrets.h`. Without a token, movie mode is off.

LVGL's widgets live in PSRAM (`lv_conf.h`, `LV_MEM_CUSTOM_ALLOC`). That raised free internal RAM
with Wi-Fi up from ~77 KB to ~120 KB, and made page swipes about 6% slower. Socket code must not
run on a PSRAM stack: lwIP asserts.

### Previewing the UI on the Mac

`make -C tools/sim OUT=/tmp/homebot-sim` builds the UI natively with stubbed HomeBot data, drives
it with scripted touches through a real LVGL pointer (so the gesture hook runs as on the board),
and writes a PNG per screen plus `sheet.png` (needs clang and Pillow, after `make deps`): Home
(`h*`), the overlays (`o*`), the scene wheel (`w*`) and movie mode (`m*`). It also checks that
Home's partial redraws (cat, pupils, collar) match a full redraw, and that a swipe from the bezel
on the dials sends no command.

### Fonts

`src/fonts/` is generated by `tools/fonts/make_fonts.py` from Inter (OFL) and Material Icons
(Apache 2.0); see the script header for the source URLs. Re-run it to add icons or sizes.

## Performance (touch and rendering)

Measured on the board with `make flash BENCH=1`, a self-driving benchmark that swipes through
every page, then times a full redraw of each page with each widget hidden in turn (read-only
API calls only). The normal build prints a `[perf]` line every 5 s: frames, frame time, touch
reads, the longest gap between touch reads, and internal heap.

| | Before (2026-11-27) | After |
|---|---|---|
| Longest gap between touch reads | up to 155 ms (taps shorter than a frame were lost) | 10 ms, steady 100 Hz |
| Page swipe, mean frame time across pages | 73 ms (~14 fps) | 60 ms (~17 fps) |
| Lights page swipe | 119 ms (~8 fps) | 61 ms (~16 fps) |
| Face animation | 20-29 ms/frame | 16-19 ms/frame (up to ~40 fps) |

What changed:
- **Touch** is sampled by its own task at 100 Hz (above LVGL's priority) into a queue, and the
  LVGL read callback drains it (`continue_reading`), so every press and release is replayed in
  order even when a frame took 60 ms. One 5-byte I2C transaction per read at 400 kHz (~0.27 ms).
  A tap now has to move 12 px before it turns into a scroll (default 10), which makes taps on a
  small round screen harder to lose to an accidental drag.
- **Rendering**: `-O2` instead of `-Os`; draw buffers in internal RAM (24-line chunks, two draw
  buffers plus the rotate buffer); no second full-screen background fill under the tileview; the
  Lights bulb glow is an outline ring instead of a 48 px blurred shadow (no shadow cache, so it
  was re-blurred every frame); `LV_MEMCPY_MEMSET_STD`; and `src/fast_ring.*` draws the big
  `lv_arc` rings (dials, bezel progress) touching only ring pixels instead of LVGL 8's masked
  bounding-box fill.

Where the time still goes: an empty black frame costs 32-34 ms, which is the 40 MHz QSPI transfer
of 434 KB (plus a 3 ms software rotation). Pages add 10-30 ms of LVGL software rendering on top
(text-heavy lists like Scenes and Ask are the slowest). So full-screen swipes top out around
15-25 fps on this board; small updates (button presses, the Face) are fast because only the
changed area is redrawn.

Not done, and why:
- **LVGL 9 / esp_lvgl_port**: the ESP32-S3 has no 2D GPU (the PPA is ESP32-P4 only), so LVGL 9
  would still render in software at a similar speed, and esp_lvgl_port packages what this code
  already does (LVGL task, DMA flush with ready callback, tick timer). Porting ~2000 lines of
  v8 UI isn't worth it for no speed-up.
- **80 MHz QSPI** would halve the 31 ms transfer, but the panel pins go through the GPIO matrix
  and the CO5300 limit isn't documented here; it needs someone watching the screen for
  corruption. Try `pclk_hz` in `src/board/esp_lcd_sh8601.h` if you want to experiment.
- **Panel-side rotation** (MADCTL) instead of the software rotate would save ~3 ms/frame and a
  buffer, but an earlier attempt at non-software rotation glitched; untested since.

Note: the `[homebot] /api/entities -> -1 / -11` lines you may see are HomeBot dropping
connections (the Mac itself sees the same failures on `/api/health`); the bot retries on the
next poll.

## Setup

One-time requirements: `arduino-cli` and ESP32 Arduino core 3.x, the same as `../amoled-1.43`.

```bash
cd homebot-bot
make deps       # LVGL 8.4.0 + ArduinoJson 7 into ./libraries (git-ignored)
make secrets    # creates secrets.h and copies the API key from ~/HomeServer/Apps/homebot/.env
```

Then edit `secrets.h` and add your networks to `WIFI_NETWORKS` (e.g. home Wi-Fi,
phone hotspot). The ESP32-S3 joins **2.4 GHz** networks only and connects to whichever
configured network has the strongest signal. Check `HOMEBOT_HOST` while you're in there.

```bash
make build      # compile only
make flash      # compile + upload to /dev/cu.usbmodem*
make monitor    # serial log at 115200
make flash BENCH=1  # self-driving swipe + redraw benchmark (serial log), then `make flash` again
make flash TOUCHLOG=1  # log every raw touch-panel report and I2C error, to chase phantom touches
```

If the port vanishes: hold BOOT, tap RESET, release BOOT, then `make flash`.

## Secrets

- `secrets.h` is git-ignored (see `.gitignore`), and `make secrets` creates it with mode 600.
- Without `secrets.h`, the build falls back to placeholder values from `secrets.example.h`,
  and the screen shows "No secrets.h".
- `make secrets` never overwrites an existing `secrets.h` and never prints the key.

**About the API key:** HomeBot has a single API key, and it also controls Docker
containers, backups and the Cloudflare tunnel (see `Apps/homebot/core/auth.py`). If you
lose a device carrying it, rotate `HOMEBOT_API_KEY` in HomeBot's `.env`. A scoped,
device-only key (limited to entities, scenes, skills and chat) on the HomeBot side
would be the proper fix.

The bot talks plain HTTP on the LAN, so the key is visible to anyone sniffing your Wi-Fi.
That's fine at home. Don't point it at the public tunnel without TLS.

## HomeBot connection facts

- Core API: FastAPI on port **8321**, bound to `0.0.0.0` (`Apps/homebot/run_server.py`).
- Host: the Mac mini's LAN address, `192.168.68.100` at the time of writing. This is
  a DHCP address, so reserve it in the Deco app or update `secrets.h` if it changes.
- Auth: an `X-API-Key` header on every `/api/*` route. `/api/health` is public, and
  the bot calls it at boot.
- `/api/entities` is about 25 KB. The bot parses it with an ArduinoJson filter and
  keeps only `light`, `switch` and `fan` entities, plus temperature, humidity and PM2.5.
- `/api/skills` returns a bare list, and only `active` skills can be executed. Skills in
  `ai` mode go through the local LLM, so they and chat get a 60 s timeout (HTTPClient caps at 65 s).
- `/api/scenes` is empty today. Scenes you save in the dashboard will show up automatically.

## Code layout

```
homebot-bot.ino        setup(): touch, display, UI, network task
lv_conf.h              LVGL config (copied into libraries/ at build time): Montserrat 12-40, malloc'd heap (PSRAM)
secrets.example.h      template for secrets.h
src/board/             display + touch driver, adapted from Waveshare 07_LVGL_Test
src/homebot_api.*      Wi-Fi, HTTP client, job queue on its own FreeRTOS task
src/ui.*               the LVGL pages, screen power, IMU
src/face.*             the animated Face page (moods, reactions, speech bubble)
src/fast_ring.*        fast renderer for the big lv_arc rings
src/fonts/             generated Inter + Material Icons fonts
tools/cat/              Pumpkin sprite pack generator (make cat)
tools/fonts/            font generator (src/fonts/)
tools/sim/              desktop UI simulator
docs/                   ui-v1 renders, ui-v2 design/plan/protocol/decisions/mockups
scripts/fill_secrets.py
```

Threading: LVGL runs on its own task, and every HTTP call runs on `homebot_net`, fed by
a queue. Results reach the UI through `ui_on_*` callbacks while the LVGL lock is held,
so a slow chat reply never freezes touch.

## Porting to a voice board (1.43C / 1.75C)

The 1.43 board has no microphone or speaker, so the assistant is touch and text for now.
The research in `~/HomeServer/Dev/ai-charm-esp32/` points to the 1.43C or 1.75C for voice.
To move:

1. Replace `src/board/` with that board's display, touch and audio drivers. The UI only
   needs `board_display_init`, `board_lvgl_lock/unlock` and `board_set_brightness`.
2. Adjust the resolution in `lcd_config.h`. The 1.75 is also 466x466, so the UI carries over.
3. Add push-to-talk on the Ask page. HomeBot already does speech-to-text and TTS for
   Telegram (`core/stt.py`, `routes_voice.py`). Alternatively, run a XiaoZhi server
   pointed at HomeBot's OpenAI-compatible endpoint (`<mac-ip>:8000/v1`).

## Next ideas

- Live updates over `/ws/events` instead of polling (needs a signed ticket, see `auth.py`).
- Stream chat replies via `/api/chat/stream` (each SSE `content` is the full text so far).
- Battery %, deep sleep and IMU wake for the bag-charm build.
- Camera snapshot page (`POST /api/cameras/{id}/snapshot`, JPEG decode).
