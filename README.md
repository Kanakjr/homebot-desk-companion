# HomeBot Desk Companion (ESP32-S3 UI v2 + Mac mini Companion)

A round **466×466 AMOLED** desk companion built around the **Stepped Chonk Cat** mascot and a unified **Pixel-Block LED** design language — pairing Waveshare ESP32-S3 firmware with a zero-dependency Python companion daemon on macOS.

> **Interactive Design Studios** (open directly in any browser):
> - [`homebot-bot/docs/ui-v2/chonk-cat-studio.html`](homebot-bot/docs/ui-v2/chonk-cat-studio.html) — 16 editable 12×10 stencils & simulator
> - [`homebot-bot/docs/ui-v2/orbit-scratchpad.html`](homebot-bot/docs/ui-v2/orbit-scratchpad.html) — 10 context-driven Stepped Chonk Cat profiles
> - [`homebot-bot/docs/ui-v2/deck-scratchpad.html`](homebot-bot/docs/ui-v2/deck-scratchpad.html) — 1:1 scaled (466×466) cross-map & glyph safety auditor
> - [`homebot-bot/docs/ui-v2/variations.html`](homebot-bot/docs/ui-v2/variations.html) — 5×4 Pixel-Block LED variations studio

---

## Screen Gallery

Rendered directly from the LVGL 8.4 desktop simulator and the 12×10 `uint16_t` Stepped Chonk Cat bitmasks (`homebot-bot/tools/sim/make_showcase.py`).

### 1. Core Pixel-Block UI
![Core Pixel-Block UI](assets/strip-1-core.png)

### 2. AI Crew, Media & Cinema Mode
![AI Crew, Media & Cinema Mode](assets/strip-2-agents-media.png)

### 3. Live Seek, Pop-In Alerts & States
![Live Seek, Pop-In Alerts & States](assets/strip-3-alerts-seek.png)

### 4. Stepped Chonk Cat Context Profiles
![Stepped Chonk Cat Context Profiles](assets/strip-4-profiles.png)

---

## System Architecture

```mermaid
flowchart LR
  subgraph MAC["Mac mini (HomeServer)"]
    MC["MonitorControl / External Display"]
    SP["Spotify & Active App\n(signals.py)"]
    CH["Claude Code Hooks\n(~/.claude/settings.json)"]
    AG["Antigravity / Gemini\nLocal Transcripts"]
    BN["hb-notify\n(Build / CI alerts)"]
    CN["Cinema Plugin"]
    HB["HomeBot Core API\n127.0.0.1:8321"]

    subgraph CMP["homebot-companion (Python stdlib, launchd)"]
      HS["HTTP Hook Server\n127.0.0.1:8346\n/claude  /build  /state"]
      CTX["Context Engine\n(context.py)"]
      REG["Agent Registry\n(agents.py)"]
      ST["SysStats & Brightness\n(stats.py)"]
      HUB["TCP Hub\n0.0.0.0:8345"]
    end
  end

  subgraph ESP["Waveshare ESP32-S3-Touch-AMOLED-1.43"]
    LINK["companion.cpp\nTCP + mDNS"]
    API["homebot_api.cpp\nAsync HTTP Queue"]
    PROF["avatar_profiles\n(11 plugin profiles)"]
    UI["LVGL 8.4 Pixel-Block UI\n(ui.cpp + pixel_ui.h + movie.cpp)"]
  end

  CH --> HS
  BN --> HS
  AG --> REG
  MC --> ST
  SP --> CTX
  CN --> HUB
  HS --> REG
  HS --> CTX
  REG --> HUB
  CTX --> HUB
  ST --> HUB

  HUB <-->|"newline JSON\n(token auth)"| LINK
  HB <-->|"REST + X-API-Key"| API
  LINK --> PROF --> UI
  API --> UI
```

---

## Navigation & Swipe Map

Every screen shares the same **true-black AMOLED + Pixel-Block LED** visual language — zero grey rectangular boxes, crisp square pixel blocks with true-black gaps, and ASCII-safe bitmap fonts (`hb_inter_16/20/24/32` + `hb_clock_96`).

```mermaid
flowchart TD
  HOME["HOME (Avatar-First)\nBig Stepped Chonk Cat (px=20)\nDim Pixel-Block Segmented Rim\nSmart Context Caption"]
  STATS["STATS-UP (Open-Air Crosshair)\nTEMP / CPU / DISK / RAM\nDashed Pixel Hairlines\nSmall Cat + Agent Dots"]
  CREW["SWIPE UP: CREW\nClaude (amber) + Gemini (blue)\nDual Pixel Quota Arcs\nRepo Rows + CLD/GEM Badges"]
  ROOM["SWIPE RIGHT: ROOM\nPixel Radial Quadrant Arcs\nWORK / MOVIE / SLEEP / AIR\nTemp · Air · Humidity"]
  MEDIA["SWIPE LEFT: MEDIA\nPixel-Block Volume Dial\nSquare Pixel Knob\nPlay / Pause / Skip"]
  ACT["SWIPE DOWN: ACTION WHEEL\nDouble-Ring Pixel Wedges\nMOVIE / WORK / SLEEP / AIR\nCenter Stepped Chonk Cat"]
  MOVIE["AUTO: MOVIE / CINEMA\nPixel-Block Seek Reel\nAmber Stepped Chonk Cat\n-10 / +30 / Ambience Cycle"]

  HOME <-->|"Tap Center or Edge\n(10 s auto-return)"| STATS
  HOME <-->|"Swipe Up / Back"| CREW
  HOME <-->|"Swipe Right / Back"| ROOM
  HOME <-->|"Swipe Left / Back"| MEDIA
  HOME <-->|"Swipe Down / Back"| ACT
  HOME -.->|"Cinema playing"| MOVIE
```

---

## Context Engine Priority

```mermaid
flowchart TD
  A["Incoming Signals (every 2–5 s + hooks)"] --> B{"Cinema playing?"}
  B -- Yes --> C["cinema · Amber loaf watching + Pixel seek reel"]
  B -- No --> D{"Mac hot (CPU >= 92%)?"}
  D -- Yes --> E["hot · Orange error jitter + crimson rim"]
  D -- No --> F{"Agent waiting for input?"}
  F -- Yes --> G["waiting · Pinned amber hop + pop-in"]
  F -- No --> H{"Build active / failed?"}
  H -- Yes --> I["build_run / build_ok / build_fail"]
  H -- No --> J{"Spotify playing?"}
  J -- Yes --> K["music · Groove bob + Track · Artist"]
  J -- No --> L{"Agent working or coding app?"}
  L -- Yes --> M["coding · Typing bob + repo / count"]
  L -- No --> N{"Night (23:00–06:00) or HomeBot event?"}
  N -- Yes --> O["homebot · Pure calm sleep loaf + Air"]
  N -- No --> P["orbit · Calm breathe + active app / CPU%"]
```

---

## Features

| Area | What's Built |
|---|---|
| **Mascot** | **Stepped Chonk Cat** — 16-frame 12×10 `uint16_t` bitmasks (640 B flash, 2 px true-black block gaps, instant recoloring). v1 Pumpkin is fully retired across every screen including Movie mode. |
| **Pixel-Block UI** | Shared [`pixel_ui.h`](homebot-bot/src/pixel_ui.h) primitives (`pixel_arc_draw`, `pixel_hline_draw`, `pixel_vline_draw`) powering Home, Stats-Up, Room, Media, Crew, Action Wheel, and Movie/Cinema seek reel. |
| **Plugin Profiles** | Extensible [`avatar_profiles.{h,cpp}`](homebot-bot/src/avatar_profiles.cpp) registry with 11 profiles: `orbit`, `coding`, `waiting`, `build_run`, `build_ok`, `build_fail`, `music`, `cinema`, `hot`, `homebot`, `3d_print`. |
| **Crew (Claude + Gemini)** | Live dual quota arcs — **Claude** (`~/.claude/projects/**/*.jsonl` 5h token estimate) + **Gemini** (local Antigravity transcript activity estimate) — with `CLD` / `GEM` badges and read-only `focus_session` window activation. |
| **Brightness Sync** | Reads main display brightness (`value16 * SwBrightness`) from MonitorControl (fallback: `DisplayServices`) and maps `0–100%` to AMOLED `20–185` (boot `0x5A`, night cap `36`). |
| **Hooks & Pop-ins** | Safe `--dry-run`-first [`install_claude_hooks.py`](homebot-companion/scripts/install_claude_hooks.py) (timestamped backups), `bin/hb-claude-hook`, and `bin/hb-notify` for instant Stepped Chonk Cat toast pop-ins. |
| **Desktop Simulator** | Headless LVGL SDL renderer (`homebot-bot/tools/sim/`) with partial-refresh mismatch checks (`0` mismatches) and PNG export for every screen. |

---

## Hardware

| Spec | Detail |
|---|---|
| Board | Waveshare **ESP32-S3-Touch-AMOLED-1.43** (8 MB OPI PSRAM, 16 MB flash) |
| Display | 466×466 round AMOLED (CO5300 / SH8601 QSPI 40 MHz) |
| Touch / IMU | FT3168 (100 Hz, debounced) + QMI8658 (tilt / face-down) |
| Audio | None (visual/silent companion) |
| Firmware | ~2.16 MB (68% of 3 MB app partition), ~69 KB RAM (21%) |

---

## Repository Structure

```text
esp-hardware-project/
├── homebot-bot/                   # ESP32-S3 Arduino / LVGL 8.4 firmware
│   ├── src/
│   │   ├── board/                 # CO5300/SH8601 display, FT3168 touch, QMI8658 IMU
│   │   ├── pixel_ui.h             # Shared Pixel-Block LED arc & dashed divider primitives
│   │   ├── chonk_cat_stencils.h   # 16-frame 12x10 Stepped Chonk Cat bitmasks (640 B)
│   │   ├── avatar_profiles.*      # Extensible 11-profile context animation plugin registry
│   │   ├── chonk_popin.*          # Top-layer pop-in alert widget
│   │   ├── movie.*                # Cinema mode (Pixel-Block seek reel + amber Chonk Cat)
│   │   ├── ui.*                   # All 5 Pixel-Block screens, gestures, brightness sync
│   │   ├── companion.*            # TCP + mDNS link to Mac mini companion
│   │   └── homebot_api.*          # Async HTTP job queue for HomeBot core (:8321)
│   ├── tools/sim/                 # Headless LVGL desktop simulator + PNG renderer
│   ├── tools/fonts/               # Inter & Material Icons bitmap generator
│   └── docs/ui-v2/                # Design specs & interactive HTML scratchpads
└── homebot-companion/             # Python stdlib-only macOS daemon (launchd)
    ├── companion.py               # TCP hub (:8345) & Bonjour advertiser
    ├── hookserver.py              # Local HTTP hook server (127.0.0.1:8346)
    ├── agents.py                  # Claude + Gemini session registry & usage estimators
    ├── context.py                 # Priority rules engine (5 s hold, pin, cooldown)
    ├── signals.py                 # Frontmost app, HID idle time, Spotify polling
    ├── stats.py                   # CPU, RAM, disk, thermal, net, MonitorControl brightness
    ├── bin/                       # hb-claude-hook, hb-notify
    └── scripts/                   # install_claude_hooks.py (--dry-run default)
```

---

## Quick Start

```bash
# 1. Companion tests (stdlib-only)
cd homebot-companion
/opt/homebrew/bin/python3 -m unittest -v test_companion test_v2_context

# 2. Preview Claude Code hooks (dry-run by default; add --apply to install)
python3 scripts/install_claude_hooks.py

# 3. Run the desktop simulator (0 partial-refresh mismatches)
cd ../homebot-bot
make -C tools/sim OUT=/tmp/homebot-sim

# 4. Compile & flash ESP32-S3 firmware
make build
arduino-cli upload \
  --fqbn "esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB" \
  --port /dev/cu.usbmodem13201 --input-dir build

# 5. Send a live pop-in test
~/HomeServer/Apps/homebot-companion/bin/hb-notify build done homebot-bot
```

---

## Design Guardrails & Roadmap

### Guardrails
- **Read-only agent cards**: the board never approves or answers Claude Code tool prompts (`focus_session` only activates the window).
- **Stdlib-only companion**: launchd runs Homebrew Python with no venv.
- **Glyph safety**: `hb_inter_*` fonts only embed ASCII `0x20–0x7E` plus `°`, `·`, `…`. Never emit `µ`, `³`, or `—` in UI labels.
- **Secrets never committed**: `secrets.h` and `.env` stay gitignored; run `gitleaks git --pre-commit --staged --redact` before commits.

### Roadmap
- [ ] **Petting & IMU interactions**: swipe across the big cat for a happy hop; subtle QMI8658 tilt nudge on the floating spark pixel.
- [ ] **Next-meeting / Calendar profile**: 1-row addition to `avatar_profiles.cpp` driven by macOS EventKit/osascript.
- [ ] **HomeServer health alert profile**: pop-in when core API (`:8321`) or Docker containers degrade.
- [ ] **Custom per-repo colors & pixel transitions**: smoother slide/dissolve animations across screens.
- [ ] **Retire dead legacy `cat.*` / `face.*` source**: reclaim flash & tidy `homebot-bot/src/` once fully unreferenced.
