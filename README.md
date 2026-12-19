# HomeBot Desk Companion: a mini companion for your desk

A round **466×466 AMOLED** that sits on your desk and shows your music, lights, movies and coding agents at a glance: a **Stepped Chonk Cat** mascot, a **Pixel-Block LED** design language, and a **zero-reflash Python plugin** companion on the Mac with a localhost **Web Tile Store**.

**→ Install it from your browser: [kanakjr.github.io/homebot-desk-companion](https://kanakjr.github.io/homebot-desk-companion/)** (firmware 2.4, works out of the box in demo mode).

**How it got here:** [The journey](docs/JOURNEY.md): from a few swipeable pages to an installable desk companion, with what changed and why at each step. And the [tap-gesture study](docs/GESTURES.md): teaching the board to feel a knock, and why the touch screen vetoed it.

> **Interactive Design Studios** (open directly in any browser):
> - [`homebot-bot/docs/ui-v2/watch-os-blueprint.html`](homebot-bot/docs/ui-v2/watch-os-blueprint.html) — Watch OS spatial map, interactive D-pad simulator, Tile Store catalog & glyph auditor
> - [`homebot-bot/docs/ui-v2/slot4-studio.html`](homebot-bot/docs/ui-v2/slot4-studio.html) — 6 Slot 4 concepts (Pixel Pet, Equalizer, Git Streak, Macros & more)
> - [`homebot-bot/docs/ui-v2/chonk-cat-studio.html`](homebot-bot/docs/ui-v2/chonk-cat-studio.html) — 16 editable 12×10 stencils & live simulator
> - [`homebot-bot/docs/ui-v2/orbit-scratchpad.html`](homebot-bot/docs/ui-v2/orbit-scratchpad.html) — 10 context-driven Stepped Chonk Cat profiles
> - [`homebot-bot/docs/ui-v2/deck-scratchpad.html`](homebot-bot/docs/ui-v2/deck-scratchpad.html) — 1:1 scaled (466×466) cross-map & glyph safety auditor
> - [`homebot-bot/docs/ui-v2/variations.html`](homebot-bot/docs/ui-v2/variations.html) — 5×4 Pixel-Block LED variations studio

## Build your own

**Install from your browser: [kanakjr.github.io/homebot-desk-companion](https://kanakjr.github.io/homebot-desk-companion/)** (Chrome or Edge on a desktop).

1. Get a [Waveshare ESP32-S3-Touch-AMOLED-1.43](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.43) and a USB-C data cable.
2. Click **Install on your board**. The installer flashes the firmware and then asks for your 2.4 GHz Wi-Fi ([Improv](https://www.improv-wifi.com/)).
3. Open `http://homebot-bot.local` (or the address the installer shows) to set your HomeBot server, the Mac companion token, time zone and an admin password.

With nothing configured the board runs **demo mode** (sample lights, music, Mac stats and an agent), so every screen works out of the box.

| | |
|---|---|
| **Setup network** | No Wi-Fi yet, or **BOOT held 5 s**: the board opens `HomeBot-Setup-XXXX` (WPA2, password and QR on screen) and a settings page at `192.168.4.1` for 10 minutes. |
| **Settings page** | `homebot-bot.local`. Saved keys, tokens and passwords are write-only. Once a secret is saved, the page needs the admin password (user `admin`) or the setup window above. |
| **Updates** | Install again from the site (keeps settings), upload a `.bin` on the settings page, or ArduinoOTA with the admin password (off until one is set). |
| **From source** | `cd homebot-bot && make deps && make build PUBLIC=1` builds the same image as the site; `make secrets && make flash` builds one with your values compiled in. `make web` produces the flasher files. |

### HomeBot server

The board talks to a small REST API on your network (`X-API-Key` header). Anything that serves these routes works:

| Route | Used for |
|---|---|
| `GET /api/entities` | `{"domains": {"light": {"entities": [...]}, "switch": ..., "fan": ..., "sensor": ..., "media_player": ...}}`, Home Assistant style `entity_id`, `state`, `attributes` |
| `POST /api/entities/{id}/light` | `{"state": "on", "brightness": n, "color_temp_kelvin": k \| "rgb_color": [r,g,b]}` |
| `POST /api/entities/{id}/action` | `{"action": "turn_on" \| "turn_off" \| "media_play" ..., "params": {...}}` |
| `POST /api/entities/{id}/climate` | `{"mode": "auto"}` (air purifier fan modes) |
| `GET /api/scenes`, `GET /api/skills`, `POST /api/chat` | Scene wheel, skills and the assistant (optional) |

---

## Screen Gallery

Rendered directly from the LVGL 8.4 desktop simulator and the 12×10 `uint16_t` Stepped Chonk Cat bitmasks (`homebot-bot/tools/sim/make_showcase.py`).

### 1. Watch OS Fixed Cross · Pixel-Block UI
![Watch OS Fixed Cross](assets/strip-1-core.png)

### 2. Dynamic Tile Carousel · Plugin-Driven
![Dynamic Tile Carousel](assets/strip-2-agents-media.png)

### 3. Media EQ, Cinema Mode, Pop-Ins & Tile Store
![Media EQ, Cinema Mode, Pop-Ins & Tile Store](assets/strip-3-alerts-seek.png)

### 4. Stepped Chonk Cat Context Profiles
![Stepped Chonk Cat Context Profiles](assets/strip-4-profiles.png)

---

## Transport & Mac Stats FAQ

### How does the Mac send data to the ESP32-S3 (HTTP vs TCP vs USB-C)?
| Channel | Purpose | Protocol |
|---|---|---|
| **Wi-Fi LAN (`:8345`)** | Primary live data stream (stats, context, agents, tiles, movie seek, brightness) | **Newline-delimited JSON over persistent TCP** (token-authenticated + Bonjour mDNS `_homebot-companion._tcp`) |
| **Localhost HTTP (`127.0.0.1:8346`)** | Web Tile Store UI (`/`), Tile Store REST API (`/tiles*`), Claude Code hooks (`/claude`), build alerts (`/build`), state debug (`/state`) | HTTP/1.1 JSON (Tile Store is localhost-only; `/claude` & `/build` require `x-hook-token`) |
| **HomeBot Core (`127.0.0.1:8321`)** | Optional smart-room lights, air purifier, sensors & scenes | REST + `X-API-Key` (disable `room` plugin if you don't use HomeBot) |
| **USB-C** | Power, firmware flashing, and serial debug logs (`115200` baud) | USB-CDC (no telemetry required over cable; optional fallback can be added later) |

Using a persistent **Wi-Fi TCP socket** instead of HTTP polling gives instant sub-second pop-ins (Claude waiting alerts, Spotify track changes, live `+ Add Tile` pushes) with zero TLS/polling overhead on the ESP32-S3.

### Is there an open-source macOS stats tool?
Out of the box, [`stats.py`](homebot-companion/stats.py) is **zero-dependency Python stdlib** using native macOS tools (`sysctl`, `ps`, `netstat`, `NSProcessInfo.thermalState`, `shutil.disk_usage`, and MonitorControl plist / `DisplayServices` for external display brightness).

If you want deeper Apple Silicon telemetry (GPU utilization, SoC wattage, fans, temperatures), you can drop in a plugin wrapping open-source tools like **[`macmon`](https://github.com/vladkens/macmon)**, **[`asitop`](https://github.com/tlkh/asitop)**, or **[`Stats`](https://github.com/exelban/stats)** — no firmware reflash needed.

---

## System Architecture

```mermaid
flowchart LR
  subgraph MAC["Mac mini / MacBook (macOS)"]
    MC["MonitorControl / External Display"]
    SP["Spotify & Active App\n(signals.py)"]
    CH["Claude Code Hooks\n(~/.claude/settings.json)"]
    AG["Antigravity / Gemini\nLocal Transcripts"]
    GH["GitHub CLI (gh api graphql)\n+ Local git fallback"]
    BN["hb-notify\n(Build / CI alerts)"]
    CN["Cinema Plugin"]
    HB["HomeBot Core API\n127.0.0.1:8321 (optional)"]

    subgraph CMP["homebot-companion (Python stdlib, launchd)"]
      HS["HTTP Hook Server & Web Tile Store\nhttp://127.0.0.1:8346"]
      PM["PluginManager\n(plugins/*.py + plugins.json)"]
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
    UI["LVGL 8.4 Watch OS 2.1\n(ui.cpp + watch_screens.cpp + pixel_ui.h + movie.cpp)"]
  end

  CH --> HS
  BN --> HS
  AG --> REG
  GH --> PM
  MC --> ST
  SP --> CTX
  CN --> HUB
  HS <--> PM
  HS --> REG
  HS --> CTX
  PM --> HUB
  REG --> HUB
  CTX --> HUB
  ST --> HUB

  HUB <-->|"newline JSON\n(token auth)"| LINK
  HB <-->|"REST + X-API-Key"| API
  LINK --> PROF --> UI
  API --> UI
```

---

## Watch OS 2.1 Navigation Map

Inspired by **Samsung Galaxy Watch**: a **Fixed Cross** for core daily screens, plus an **extensible right-side Tile Carousel** powered by JSON plugins (ending in **`+ ADD TILE`**).

```mermaid
flowchart LR
  subgraph CROSS["Fixed Cross"]
    HOME["HOME · Avatar-First\nStepped Chonk Cat (px=20)\nDim Pixel-Block Rim\nSmart Context Caption"]
    STATS["STATS-UP · Crosshair\nTEMP / CPU / DISK / RAM\nDashed Pixel Hairlines"]
    CREW["SWIPE UP · CREW\nClaude (amber) + Gemini (blue)\nDual Quota Arcs + Repo Rows"]
    MEDIA["SWIPE LEFT · MEDIA\n28-Bar Radial Pixel EQ\nPixel Volume Dial + Controls"]
    PET["SWIPE DOWN · PIXEL PET\nFocus XP Ring + Toy Ball\nPET / PLAY / BREW"]
    MOVIE["AUTO · MOVIE / CINEMA\nPixel-Block Seek Reel\nAmber Chonk Cat"]
  end

  subgraph TILES["SWIPE RIGHT · Dynamic Tile Carousel (Tap-Only + Top Dots)"]
    T0["Tile 1: Room\n(quad_arcs)"]
    T1["Tile 2: Pulse\n(sparkline_kv)"]
    T2["Tile 3: Git Streak\n(matrix_grid)"]
    T3["Tile 4: Mac Macros\n(button_ring)"]
    STORE["+ ADD TILE\n(Web Store: 127.0.0.1:8346)"]
  end

  HOME <-->|"Tap Center / Edge"| STATS
  HOME <-->|"Swipe Up / Down"| CREW
  HOME <-->|"Swipe Down / Up"| PET
  HOME <-->|"Swipe Left / Right"| MEDIA
  HOME -.->|"Cinema playing"| MOVIE
  HOME <-->|"Swipe Right / Left"| T0
  T0 <-->|"Swipe → / ←"| T1
  T1 <-->|"Swipe → / ←"| T2
  T2 <-->|"Swipe → / ←"| T3
  T3 <-->|"Swipe → / ←"| STORE
```

---

## Plugin Architecture & Web Tile Store

Open **`http://127.0.0.1:8346/`** in your browser to:
- **Toggle plugins ON/OFF** (e.g., disable `room` if you don't run HomeBot, enable `printer`, `calendar`, or `ops`)
- **Reorder** the right-hand ESP32-S3 tile carousel live (`←` / `→`)
- **Edit per-plugin settings** (`github_user`, `repo_path`, `cpu_alert_pct`, etc.)

Changes persist to `homebot-companion/plugins.json` (gitignored; template at [`plugins.example.json`](homebot-companion/plugins.example.json)) and push immediately over TCP `:8345` — **zero firmware recompiling or reflashing**.

### Built-In Plugins (`homebot-companion/plugins/`)
| ID | Template | Default | What It Shows / Does |
|---|---|---|---|
| `room` | `quad_arcs` | On | `WORK`, `MOVIE`, `SLEEP`, `AIR` HomeBot scene arcs + live temp/air/humidity |
| `pulse` | `sparkline_kv` | On | 16-sample rolling CPU sparkline, live net `MB/s`, top CPU/RAM apps |
| `git` | `matrix_grid` | On | Real GitHub 10×5 contribution heatmap via `gh api graphql` (auto-detects login) + local `git log` fallback |
| `macros` | `button_ring` | On | Safe Mac controls: `LOCK`, `AWAKE` (`caffeinate -d`), `MUTE`, `DISP`, `PING` |
| `printer` | `metric_ring` | Store | 3D printer progress ring (enable when running Bambu/OctoPrint/HomeBot) |
| `calendar` | `metric_ring` | Store | Next meeting countdown ring |
| `ops` | `sparkline_kv` | Store | HomeServer / service health sparkline |

### Write a New Tile Plugin in ~20 Lines
Drop any file into `homebot-companion/plugins/<name>.py` and restart `com.homebot.companion`. The firmware renders it automatically using one of 5 built-in Pixel-Block templates: `quad_arcs`, `sparkline_kv`, `matrix_grid`, `button_ring`, or `metric_ring`.

```python
PLUGIN_META = {
    "id": "pomodoro",
    "name": "Focus Timer",
    "desc": "25-minute deep work ring.",
    "tpl": "metric_ring",          # quad_arcs | sparkline_kv | matrix_grid | button_ring | metric_ring
    "accent": "#f59e0b",
    "default_enabled": False,
    "settings_schema": [{"key": "minutes", "label": "Minutes", "default": 25}],
}

def render_tile(ctx, settings):
    return {
        "title": "FOCUS",
        "metric": "18:42",
        "sub": "Deep work block",
        "pct": 68,
    }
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

## Instagram Reel Demo Script (~40 s)

Shoot at 60 fps, close-up macro lens on the 1.43" round AMOLED + Mac screen side-by-side:

| Time | Shot | On-Screen Hook / Action |
|---|---|---|
| **0–4 s** | Macro close-up of the Stepped Chonk Cat blinking + breathing on true-black OLED | *"I built a tiny Galaxy Watch for my Mac desk — with a pixel cat & its own App Store."* |
| **4–10 s** | Tap center → Stats-Up Crosshair flashes; swipe **↑** to **Crew** showing live `CLD` + `GEM` quota arcs | *"Tracks both Claude Code and Gemini agents live — never approves tools, just shows who needs me."* |
| **10–16 s** | Swipe **←** to **Media** while Spotify plays — 28-bar radial Pixel Equalizer dancing; drag square pixel knob | *"28-bar LED pixel equalizer + cinema seek reel when a movie starts."* |
| **16–22 s** | Swipe **↓** to **Pixel Pet** — tap `PET` and `PLAY`, cat hops with golden ball | *"Interactive pixel buddy with focus XP."* |
| **22–28 s** | Swipe **→** through **Room → Pulse → Git Streak (real heatmap!) → Mac Macros → `+ ADD TILE`** | *"Every right swipe is a zero-reflash JSON plugin."* |
| **28–35 s** | **Hero moment**: Split shot of `http://127.0.0.1:8346/` on Mac → click **`+ Add Tile`** → new dot & tile instantly appear on the ESP32-S3! | *"Toggle plugins on your Mac and watch the tile pop straight onto hardware."* |
| **35–40 s** | Quick scroll of `github.com/Kanakjr/homebot-desk-companion` README showcase strips + `watch-os-blueprint.html` | *"Open-source firmware + stdlib Python plugin daemon. Link in bio!"* |

---

## Hardware & Build Footprint

| Spec | Detail |
|---|---|
| Board | Waveshare **ESP32-S3-Touch-AMOLED-1.43** (8 MB OPI PSRAM, 16 MB flash) |
| Display | 466×466 round AMOLED (CO5300 / SH8601 QSPI 40 MHz) |
| Touch / IMU | FT3168 (100 Hz, debounced) + QMI8658 (tilt / face-down) |
| Audio | None (visual/silent companion) |
| Firmware | `1,969,687` B (**62%** of 3 MB app partition), `74,116` B RAM (**22%**) |

---

## Repository Structure

```text
homebot-desk-companion/
├── assets/                        # Rendered 4-up README showcase strips
├── homebot-bot/                   # ESP32-S3 Arduino / LVGL 8.4 Watch OS 2.1 firmware
│   ├── src/
│   │   ├── board/                 # CO5300/SH8601 display, FT3168 touch, QMI8658 IMU
│   │   ├── pixel_ui.h             # Shared Pixel-Block LED arc & dashed divider primitives
│   │   ├── chonk_cat_stencils.h   # 16-frame 12x10 Stepped Chonk Cat bitmasks (640 B)
│   │   ├── avatar_profiles.*      # Extensible 11-profile context animation plugin registry
│   │   ├── tile_types.h           # Declarative Tile Store structs (5 templates)
│   │   ├── watch_screens.*        # Pixel Pet, 28-bar Pixel EQ, Dynamic Tile Carousel + Store card
│   │   ├── chonk_popin.*          # Opaque top-layer pop-in alert widget
│   │   ├── movie.*                # Cinema mode (Pixel-Block seek reel + amber Chonk Cat)
│   │   ├── ui.*                   # Fixed Cross, gesture router, brightness sync
│   │   ├── companion.*            # TCP + mDNS link + tiles_meta/tile/tile_action
│   │   └── homebot_api.*          # Async HTTP job queue for HomeBot core (:8321)
│   ├── tools/sim/                 # Headless LVGL desktop simulator + make_showcase.py
│   └── docs/ui-v2/                # Design specs & interactive HTML studios
└── homebot-companion/             # Python stdlib-only macOS daemon (launchd)
    ├── companion.py               # TCP hub (:8345), Bonjour, plugin broadcaster
    ├── hookserver.py              # Local HTTP hooks + Web Tile Store UI (127.0.0.1:8346)
    ├── plugin_manager.py          # Auto-loader, plugins.json config, tile renderer
    ├── plugins/                   # room, pulse, git, macros, printer, calendar, ops
    ├── plugins.example.json       # Default tile order & settings template
    ├── agents.py                  # Claude Code hooks + Antigravity/Gemini discovery & quotas
    ├── context.py                 # Priority rules engine (5 s hold, pin, cooldown)
    ├── signals.py                 # Frontmost app, HID idle time, Spotify polling
    ├── stats.py                   # CPU, RAM, disk, thermal, net, MonitorControl brightness
    ├── bin/                       # hb-claude-hook, hb-notify
    └── scripts/                   # install_claude_hooks.py (--dry-run default)
```

---

## Quick Start

```bash
# 1. Companion unit tests (stdlib-only, 23 tests)
cd homebot-companion
/opt/homebrew/bin/python3 -m unittest -v test_companion test_v2_context test_plugins

# 2. Preview Claude Code hooks (dry-run by default; add --apply to install)
python3 scripts/install_claude_hooks.py

# 3. Open the Web Tile Store (after companion is running)
open http://127.0.0.1:8346/

# 4. Run the desktop simulator (0 partial-refresh mismatches)
cd ../homebot-bot
make -C tools/sim OUT=/tmp/homebot-sim

# 5. Compile & flash ESP32-S3 firmware
make build
arduino-cli upload \
  --fqbn "esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB" \
  --port /dev/cu.usbmodem13201 --input-dir build

# 6. Send a live pop-in test
~/HomeServer/Apps/homebot-companion/bin/hb-notify build done homebot-bot
```

---

## Design Guardrails & Roadmap

### Guardrails
- **Read-only agent cards**: the board never approves or answers Claude Code tool prompts (`focus_session` only activates the window).
- **Stdlib-only companion**: launchd runs Homebrew Python with no venv.
- **Glyph safety**: `hb_inter_*` fonts only embed ASCII `0x20–0x7E` plus `°`, `·`, `…`. Never emit `µ`, `³`, or `—` in UI labels.
- **Secrets never committed**: `secrets.h`, `.env`, and `plugins.json` stay gitignored; run `gitleaks git --pre-commit --staged --redact` before every commit.

### Roadmap
- [ ] **Optional `macmon` / `asitop` plugin**: GPU%, SoC wattage & fan RPM on Apple Silicon.
- [ ] **Petting & IMU interactions**: swipe across the big cat for a happy hop; QMI8658 tilt nudge on the floating spark pixel.
- [ ] **Live EventKit Calendar plugin**: feed real upcoming meetings to `calendar_next.py`.
- [ ] **HomeServer Docker/API health feed**: live container metrics into `health_ops.py`.
- [ ] **Retire dead legacy `cat.*` / `face.*` source**: reclaim flash & tidy `homebot-bot/src/` once fully unreferenced.
