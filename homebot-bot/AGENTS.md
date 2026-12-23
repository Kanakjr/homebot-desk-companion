# AGENTS.md: homebot-bot (round AMOLED board firmware)

Read this first if you are a coding agent picking up this project. Then read
`docs/ui-v2/PLAN.md` (what to build next) and `docs/ui-v2/DESIGN.md` (what it should look like).

## What this is

Firmware for a 466x466 round touch screen on Kanak's desk. It talks to two services on the
Mac mini (HomeServer):

- **HomeBot core API** (`:8321`, `X-API-Key`) for lights, plugs, purifier, sensors, scenes and skills.
- **HomeBot Companion** (`:8345`, newline JSON over TCP, its own token) for Mac stats, now-playing
  from the cinema app, and (in v2) the context engine and Claude Code agent status.

The UI is **Watch OS 2.x** (see "Where things stand" below). v1 ("Pumpkin is the home screen") is retired;
`docs/ui-v1/` and parts of `docs/ui-v2/` are kept as history.

## Hardware facts

| | |
|---|---|
| Board | Waveshare ESP32-S3-Touch-AMOLED-1.43 (ESP32-S3, 8 MB OPI PSRAM, 16 MB flash) |
| Display | 466x466 round AMOLED, CO5300 panel driven through the SH8601 QSPI driver (`src/board/esp_lcd_sh8601.*`), 40 MHz |
| Touch | FT3168 on I2C 0x38 (SDA 47, SCL 48, 400 kHz), sampled at 100 Hz by its own task |
| IMU | QMI8658 on the same I2C bus (tilt for Pumpkin's eyes, face-down, pick-up, double flicks via `src/flick.cpp`) |
| Buttons | BOOT on GPIO0 is read at runtime (`board_boot_button()`): short = back, 0.7 s = home. RESET can't be used. No PWR key (that's the 1.43C) |
| Audio | none: no microphone, no speaker |
| Orientation | `HB_ROTATION 90` in `src/board/lcd_config.h` = turned 180 degrees from Waveshare's demo (USB-C at the top). Rotation is done in software in `flush_cb`, touch is mirrored to match |
| USB | Plugged into the Mac mini; serial port `/dev/cu.usbmodem*` |
| Power | Always on (`HB_ALWAYS_ON 1`), dims at night |

## Repo map

```
homebot-bot/
  AGENTS.md, CLAUDE.md       this file (CLAUDE.md just points here)
  README.md                  user-facing description of the current UI, setup, perf notes
  Makefile                   build / flash / monitor / deps / secrets / cat
  homebot-bot.ino            setup(): touch, display, UI, network task, perf log, bench
  lv_conf.h                  LVGL 8.4 config (copied into libraries/ at build time)
  secrets.example.h          template; secrets.h is git-ignored (Wi-Fi, API key, companion token)
  src/
    board/                   display, touch (FT3168 + filters), IMU, LVGL task and lock
    homebot_api.*            Wi-Fi + HTTP job queue on its own FreeRTOS task (homebot_net)
    companion.*              TCP link to the companion, JSON parser, reconnect + Bonjour
    companion_types.h        plain structs shared with the simulator (NowPlaying, MacStats)
    companion_proto.*        hub JSON -> ui_on_* parser, Arduino-free: shared by the firmware and the emulator
    ui.*                     screens, gestures, Home controls stack, night dim, IMU handling
    face.*                   Pumpkin's moods, reactions, gaze, speech bubble
    cat.*, cat_pack.h        cat sprite renderer; cat_pack.h is generated (git-ignored)
    movie.*                  movie mode (seek ring, controls) driven by the companion
    fast_ring.*              fast anti-aliased ring/arc renderer (use it for every big ring)
    fonts/                   generated Inter + Material Icons bitmap fonts
    config.h                 timings, poll intervals, limits
  tools/
    cat/make_cat.py          renders the Pumpkin sprite packs from SVG (`make cat`)
    fonts/make_fonts.py      regenerates src/fonts/ from Inter and Material Icons TTFs
    sim/                     desktop simulator: real LVGL + scripted touches -> PNGs (sim.cpp);
                             live emulator (sim_live.cpp + live.py + live.html) and UX suite (ux_run.py).
                             tools/ is git-ignored at the repo root: add new files here with `git add -f`
  scripts/fill_secrets.py    used by `make secrets`
  docs/
    ui-v1/screens/           simulator renders of the v1 UI (what is on the board now)
    ui-v2/                   DESIGN, PLAN, PROTOCOL, DECISIONS, mockups/
```

The companion's source is `../homebot-companion/` (same repo); it is installed to and runs from
`~/HomeServer/Apps/homebot-companion` under launchd. See `../homebot-companion/AGENTS.md`.

## Commands

Run from `homebot-bot/`:

```bash
make deps                      # LVGL 8.4 + ArduinoJson into ./libraries (git-ignored), once
make secrets                   # create/fill secrets.h (never overwrites, never prints keys)
make build                     # compile only (arduino-cli, esp32 core 3.3.0, -O2)
make flash                     # compile + upload  (needs Kanak's OK, see Safety)
make monitor                   # serial log at 115200
make flash BENCH=1             # self-driving benchmark build: switches screens BY ITSELF. Reflash a normal build after
make flash TOUCHLOG=1          # logs every raw touch report and I2C error
make -C tools/sim OUT=/tmp/homebot-sim   # simulator: PNG per screen + sheet.png
python3 tools/sim/live.py --fixtures       # LIVE emulator in a browser: http://127.0.0.1:8470 (add --hub HOST:PORT for a real companion)
python3 tools/sim/ux_run.py               # UX test pass against the running emulator -> build/ux/ (see docs/ux-review/)
make cat                       # regenerate src/cat_pack.h (uv + resvg)
```

Reading serial without `make monitor` (opening the port resets the board):
`uv run -q --with pyserial python <script>` with pyserial at 115200.

Companion: `make -C ../homebot-companion test` (unit tests), `make -C ../homebot-companion restart`.

## Conventions

- **LVGL lock.** LVGL runs on its own task. Any LVGL call from another task must hold
  `board_lvgl_lock()` / `board_lvgl_unlock()`. Network results reach the UI through `ui_on_*`
  callbacks that are already called with the lock held (`UI_CALL` in companion.cpp).
- **Network off the UI task.** Every HTTP call goes through the `homebot_net` job queue
  (`homebot_api.*`); the companion link has its own task. Never block the LVGL task on I/O.
- **Memory.** LVGL objects and styles go to PSRAM (`LV_MEM_CUSTOM_ALLOC` prefers SPIRAM).
  Internal heap is tight with Wi-Fi up (~120 KB free, lowest ~106 KB): draw buffers and DMA
  buffers live there, so don't add big internal allocations. Large tables and sprite packs go
  in flash (`const`) or PSRAM. Flash use is ~68% of the 3 MB app partition.
- **Rings.** Use `fast_ring_draw` / `fast_ring_disc` (custom DRAW_MAIN on a plain object), not
  `lv_arc`: LVGL 8's masked arc fill costs 10-30 ms per big ring.
- **Text.** `lv_label_set_text_fmt` has no float support (LV_SPRINTF without float): format
  with `snprintf` first. Fonts: `hb_inter_16/20/24/32`, `hb_clock_96` (digits), `hb_icons_*`.
- **Look.** True black background, one accent colour per context, Inter text, little text.
- **Touch.** Keep the v1 filters in `src/board/lcd_bsp.c`: a press needs 4 consecutive reads
  (40 ms), a release 2 reads; I2C errors keep the previous state; 5 errors in a row release and
  cancel the touch (`board_touch_take_cancel()`), which the gesture hook must honour. Gestures
  are decided in `touch_hook` (ui.cpp), which wraps the LVGL read callback and calls
  `lv_indev_wait_release()` to stop buttons firing on swipes.
- **Perf budget.** A full-screen frame can't go below ~32 ms (40 MHz QSPI transfer of 434 KB +
  3 ms rotate), so full redraws land at 40-65 ms. Animate small regions only (partial refresh):
  an idle face should cost well under 10 ms/frame. Check the `[perf]` serial line
  (frames, avg/max ms, touch gaps, i2c errors, ghosts dropped, internal heap) after changes.
- **Partial-refresh correctness.** Anything that moves must invalidate its old and new area.
  The simulator compares partial redraws against a full redraw; keep that check at 0 mismatches.
- **Commits.** Small commits with a clear message. Generated files (`src/cat_pack.h`), `secrets.h`,
  `libraries/`, `build/` are never committed. Public GitHub repo: `Kanakjr/homebot-desk-companion`.
  Run `gitleaks git --pre-commit --staged --redact` before every commit.

## Safety rules

1. **Never flash the board, push, or merge to `main` without Kanak's OK** for that step.
2. **Simulator renders before flashing**: render every screen you changed, look at the PNGs,
   keep the partial-refresh check at 0 mismatches.
3. **Never let the board approve a Claude Code tool call** or answer a permission prompt. The
   agent card is read-only; its only action is bringing the session's window forward on the Mac.
4. Don't install the cinema plugin, change `~/.claude/settings.json` (hooks), or change the
   companion's `.env` without Kanak's OK. Back up any live file before replacing it
   (e.g. `companion.py.pre-<what>-<date>`), and say how to revert.
5. Benchmark (`BENCH=1`) builds drive the UI on their own and look like phantom touches. Tell
   Kanak before flashing one, and reflash the normal build afterwards.

## Where things stand (2026-12-19)

- **Watch OS 2.1 (`homebot-bot watch-os 2.1`)**:
  - **Fixed Cross**:
    - **Home (`UI_MAC`)**: Avatar-First **Stepped Chonk Cat** (`src/chonk_cat_stencils.h`, 2 px true-black block gaps, 640 B flash) + dim Pixel-Block segmented rim + dynamic ASCII-safe caption (`src/avatar_profiles.{h,cpp}`, 11 profiles). Tap center/edge → **Stats-Up Open-Air Crosshair** (`TEMP`, `CPU`, `DISK`, `RAM`).
    - **SWIPE ↑ Crew (`UI_CREW`), Agents 2.0**: `cr_view` = list / one session / today. A waiting row focuses at once; any other row
      opens its result (`result`, `run_s`, `edits`, `bg`) with an "Open on Mac" button (`focus_session`); the header opens today's
      recap. Back is one level (`crew_back()`: BOOT, swipe, tap). Rim = real plan limits when the hub has them, else the 24 h ring.
      Never show an estimated limit as a percentage.
    - **SWIPE ← Media & Cinema (`UI_MUSIC`)**: Pixel-Block LED volume dial + **28-bar radial Pixel Equalizer** (`watch_eq_*` with bottom cutout for `MUSIC` label).
    - **SWIPE ↓ Home controls (`UI_CONTROLS`, `build_controls` in `ui.cpp`)**: vertical card stack built from HomeBot entities: one card per light (ring = brightness, bulb = on/off), plugs (3 per card, **hold to switch**), Air (PM2.5 / temp / humidity, purifier mode pill). Finger down = next card, up = back, up on card 1 = home. No scenes: Pet, the Room card (`UI_LIGHTS`), the action wheel (`UI_CLOCK`) and the v1 scene wheel were removed (their enum slots stay, `open_screen` refuses them).
    - **Cards vs apps (pass 3)**: cards (Crew, Tiles, Home controls) go home on a swipe. Apps (Cinema = movie mode, Music, Lights colour = `UI_COLOR`, the old `UI_LIGHTS` slot) own every swipe; leave with BOOT or a swipe in from the left rim (`edge_back` in `ui.cpp`). The gesture table is in `docs/ux-review/README.md`. Cinema shows SKIP INTRO / RECAP from `np.seg`; up = subtitles (`cmd subs` → the player's C key).
    - **Metered-only switches**: `HB_METERED_ONLY` (`config.h`, default `switch.workstation,switch.desk`) are shown with watts and never switched: the UI draws them without a control and `hb_set_power` refuses them (`src/metered.cpp`).
    - **Hold-to-confirm (`src/hold_confirm.{h,cpp}`)**: 600 ms centre ring for anything that switches real hardware (plug rows, Macros tile). Single tap = hint only; slide or swipe cancels.
    - **Album-art theme**: hub `{"t":"theme","accent","accent2"}` (companion `theme.py`, Spotify CDN only, `sips` 32×32) recolours the Music ring, play button and EQ; `accent: null` = default cyan.
  - **SWIPE → Dynamic Tile Carousel (`UI_TILES`, `src/watch_screens.{h,cpp}`, `src/tile_types.h`)**:
    - Zero-reflash declarative JSON tiles (`quad_arcs`, `sparkline_kv`, `matrix_grid`, `button_ring`, `metric_ring`) pushed by `homebot-companion/plugin_manager.py`, ending in the **`+ ADD TILE` Store card** (`http://127.0.0.1:8346`).
    - Default enabled: `room`, `pulse`, `git`, `macros` (optional store tiles: `printer`, `calendar`, `ops`).
  - **Pop-ins (`src/chonk_popin.cpp`)**: Opaque dark card (`0x101118`, `LV_OPA_COVER`) nudged cleanly so Home caption never bleeds through.
- **Brightness sync**: Companion (`stats.py`) reads MonitorControl (`value16 * SwBrightness`) for the main display (fallback: `DisplayServices`) and sends `"bright"` (0..100) inside `sys`; firmware maps it to AMOLED `20..185` (boot `0x5A`, night cap `36`).
- **Design Studios**: `docs/ui-v2/{watch-os-blueprint,slot4-studio,orbit-scratchpad,deck-scratchpad,variations}.html`. `hb_inter_*` fonts only contain ASCII `0x20–0x7E` plus `°`, `·`, `…` — never emit `µ`, `³`, or `—` in UI labels.
- **Claude Code hooks**: Installed live via `python3 ../homebot-companion/scripts/install_claude_hooks.py --apply` (timestamped backup in `~/.claude/`).


## Settings, setup and the web flasher (2.4)

- `src/settings.{h,cpp}`: runtime settings (NVS namespace `homebot`) over compiled defaults from `secrets.h`/`config.h`.
  Everything that used to read `HOMEBOT_HOST`, `HOMEBOT_API_KEY`, `COMPANION_*`, `HB_TZ`, `HB_METERED_ONLY` goes through
  `settings()`. Demo mode (`settings_demo()`) = no HomeBot and no companion token, never "server unreachable".
- `src/provision.{h,cpp}`: Improv Serial, setup network + captive page, LAN settings page, upload and ArduinoOTA. Rules:
  secrets are write-only on the page; the LAN page needs the admin password once a secret is saved (or the BOOT-held
  setup window); OTA is off without an admin password. Serial commands: `imu on|off`, `setup`, `reboot`.
- `make build PUBLIC=1` (`HB_PUBLIC_BUILD`) never includes `secrets.h`. **Never publish an image built without it.**
  `.github/workflows/pages.yml` builds it on a clean runner, scans the strings and deploys `site/` + the flasher parts.
- `src/demo.{h,cpp}`: the demo data (also `scenario demo` / `demo_tick` in the live emulator).
- `src/imu_stream.{h,cpp}` + `tools/gestures/`: raw 500 Hz accel + gyro over USB for designing tap gestures.
  Don't run the IMU fast in normal use: the FT3168 touch chip shares the I2C bus and drops out for ~4 s at a time
  (docs/GESTURES.md, "What happened on the board"). Tap gestures are parked on `experiment/board-taps`.
- Cinema: no seek controls on the board (Kanak). Double-tap the cat = lights scene (`ui_dim_scene_toggle`: lights that are
  on go to 20%, again or the film ending puts them back; plugs and metered devices are never touched).
- Home: the "Needs you" pill shows while any agent waits; tap it or press BOOT on home to focus that session (focus only).
