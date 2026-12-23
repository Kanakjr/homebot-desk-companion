# The journey: building a mini companion for my desk

How a 1.43" round screen went from "a few pages that talk to my home server" to something other
people can install from a web page. This is the raw material for a blog post: what changed, why,
what didn't work, and the numbers along the way. It's kept up to date as the project moves.

![How the home screen changed](journey/home-evolution.png)

**Try it:** [kanakjr.github.io/homebot-desk-companion](https://kanakjr.github.io/homebot-desk-companion/)
(install from the browser, runs in demo mode out of the box).

---

## At a glance

| When | Milestone | What it taught me |
|---|---|---|
| Nov 19 | First firmware: swipeable pages (Lights, Devices, Scenes, Ask, Face) on the HomeBot API | It works, but page-scrolling a round screen feels like a phone squeezed into a circle |
| Nov 27 | Touch on its own 100 Hz task, `-O2`, fast rings | A full-screen frame can't go below ~32 ms over QSPI: draw less, not faster |
| Dec 17 | v1: Pumpkin the cat as the home screen, status "collar", swipe overlays, scene wheel, movie mode + Cinema bridge | A character makes it feel alive. A *big* character makes it a toy |
| Dec 17 | "Phantom touches" hunted with a 13-minute raw capture | Zero real contacts: a benchmark build was driving the UI. Still fixed the real I2C glitches it exposed |
| Dec 18 | Always-on Pumpkin rejected; a proper design cycle (Orbit, Liquid, Context deck, Day dial, Process planets, Crew) | Design on paper before code. The Mac stats were the real hero |
| Dec 19 | Watch OS 2.1: Pixel-Block LED look, tiny pixel cat, Crew (Claude + Gemini agents), Tile Store, plugin companion. Repo goes public | A tiny 2-colour mascot beats a detailed one on a 36 mm screen |
| Dec 19 | UX review on a **live emulator**: 27 of 35 checks failing | You can't judge a watch-sized UI by eye. Measure tap sizes in millimetres |
| Dec 19 | 2.2: Pet and scenes removed; Home controls stack; hold-to-confirm; album-art themes | Remove the gimmicks, add real control |
| Dec 19 | 2.3: cards vs apps, BOOT as the back key, Cinema SKIP INTRO, colour spheres | One consistent way out of every app |
| Dec 19 | 2.4: install from the browser, demo mode, setup network, OTA, Cinema lights scene, "Needs you" | Making it buildable by others is a different product than making it work for me |
| Dec 19 | Security review before going public: a cross-site request hole on the settings page, fixed | "Write-only secrets" means nothing if any web page can change where they're sent |
| Dec 19 | Tap gestures from the motion sensor: one recorded session, 25/30 classified, zero false triggers | Record first, then design: my knocks always come in twos |
| Dec 20 | Tap gestures on the board: they worked, and knocked out the touch screen. Not shipped | Shared wires are a shared budget. A clean study doesn't mean the hardware can afford it |
| Dec 20 | Night panel sleep (the AMOLED really off after 10 min untouched at night) and the I2C glitch filter, both borrowed from another project's board support | Read other people's code for your board: the useful bits are small |
| Dec 21 | The last 5 failing UX checks fixed: finger-sized Crew rows and source pill, and an equaliser that repaints only the blocks that change (4.5 full screens a second down to 0.1) | Green checks aren't proof. All of them passed while my fix was clipping the pill; the screenshot showed it |
| Dec 23 | 2.5, Agents 2.0: what each agent did, today's recap, and limits only when they're real | The old "42% used" arc was a guess against a number I made up. A blank is better than a confident wrong answer |

---

## 1. Something that works (Nov 19 – 27)

The board is a Waveshare ESP32-S3 with a 466×466 round AMOLED, capacitive touch and a 6-axis motion
sensor. The first firmware was the obvious thing: LVGL pages you swipe through, each one a list of
HomeBot devices (my home server's REST API in front of Home Assistant).

It worked, and it was the wrong shape. Scrolling pages on a circle wastes the corners you don't have,
and every page felt like a phone app crammed into a coin.

The first real engineering was speed. Touch got its own 100 Hz task feeding a queue, big rings got a
faster drawing path, and the build moved to `-O2`. The hard limit showed up early: pushing a full
466×466 frame over QSPI takes about **32 ms**, so animations have to redraw *small* areas. That rule
shaped every screen after it.

## 2. Pumpkin (Dec 17)

![v1 screens](../homebot-bot/docs/ui-v1/screens/sheet.png)

v1 made a cat, Pumpkin the orange tabby, the home screen. Around it sat a "collar" of status arcs;
edge swipes opened Lights, Music, Mac health and a Clock; holding the screen opened a scene wheel.
Movie mode arrived with a bridge to my self-hosted Cinema app, so the board knew what was playing,
with seek buttons and a progress ring.

**Phantom touches.** The board seemed to tap itself. A 13-minute untouched capture with raw touch
logging showed **zero contacts**. The "ghost" was a self-driving benchmark build left on the board.
But the capture also showed the touch panel failing an I2C read roughly every 14 s, and once for 4 s
in a row, which the code had read as "finger lifted". Fix: a press needs 40 ms, a release 20 ms,
errors keep the last state, and five errors in a row cancel the touch so nothing fires by accident.

## 3. Stop, design first (Dec 18)

Pumpkin was cute and in the way. The feedback was blunt: the cat can *pop in*, but it shouldn't be
always on; the Mac stats look better, and the screen should change with context.

So no code for a day. Two design canvases explored six concepts: **Orbit**, **Liquid**, **Context
deck**, **Day dial**, **Process planets** and **Crew** (coding agents as little creatures, inspired by
a couple of round-screen ESP32 shorts). The pick: a *context deck* decides what shows, *Orbit* is the
default face, and a *Crew* card appears when agents run. Pumpkin became a pop-in layer, then was
replaced by a much simpler original pixel cat.

The decisions, questions and answers were written down before building
([DECISIONS.md](../homebot-bot/docs/ui-v2/DECISIONS.md), [DESIGN.md](../homebot-bot/docs/ui-v2/DESIGN.md),
[PLAN.md](../homebot-bot/docs/ui-v2/PLAN.md)). One rule from that day still stands: **the board never
approves an AI agent's action.** It shows status and brings the right window forward. That's all.

## 4. Watch OS 2.1: pixels and agents (Dec 19)

![Watch OS 2.1 core screens](../assets/strip-1-core.png)
![Agents and media](../assets/strip-2-agents-media.png)

A new visual language, **Pixel-Block LED**: everything on screen is made of square "LEDs", from the
rims to the stepped "Chonk Cat". It's cheap to draw (small dirty areas) and reads well at arm's length.

- **Crew:** Claude Code and Gemini sessions, each with a status ("needs input", "flashing build",
  "done") and quota arcs. Claude Code hooks tell the Mac companion what each session is doing.
- **Mac companion:** a small Python service (stdlib only) on the Mac that streams CPU, RAM, disk,
  thermal state, now-playing and agents to the board, with plugins that load without reflashing and a
  local "Tile Store".
- **Public repo:** before pushing, personal network addresses and device names were scrubbed from
  docs and examples.

## 5. Measure it: the live emulator and a UX test suite (Dec 19)

The turning point. A Spotify card kept jumping back to home while music played. Instead of guessing,
the UI got a **live emulator**: the real `ui.cpp`, real LVGL and the real companion protocol, running on
the Mac with the board's touch filter, drivable over HTTP. On top of it, a test suite (`make ux`) that
checks things a human only notices after a week:

- **Tap targets in millimetres.** The active area is ~36 mm, so 1 mm ≈ 12.8 px. A fingertip is
  ~9 mm; the minimum comfortable target is **7 mm**.
- **Where a stray tap lands.** One tile ran LOCK / SLEEP on 100% of its area.
- **Timings.** Static cards went home after 12 s; so did Music, mid-song.
- **Redraw cost per screen** (full screens per second while idle), and a stale-pixel check that
  compares partial redraws against a full redraw.

| | Before | After |
|---|---|---|
| UX checks failing | **27 / 35** | **5 / 82** (all minor, known) |
| Music playing, untouched → home | 12 s | stays while playing (10 min cap) |
| Film ends → | stuck on the old v1 screen forever | back home |
| Stray tap on the Macros tile | 100% of it runs an action | only the drawn buttons (24%) |
| "Agent waiting for input" pop-in | gone after 6 s | 45 s, and a tap opens it |

| Before | After |
|---|---|
| ![](../homebot-bot/docs/ux-review/before/07_tapmap_tile_macros.png) | ![](../homebot-bot/docs/ux-review/after/07_tapmap_tile_macros.png) |

*Tap maps: red is "a tap here does something". Left, the whole tile was a trigger.*

Full write-up: [docs/ux-review](../homebot-bot/docs/ux-review/README.md).

## 6. Less gimmick, more control (2.2)

Honest feedback again: the virtual pet was a gimmick, and the WORK / MOVIE / SLEEP / AIR scenes were
never used. Both went. Swipe down now opens a **Home controls** stack: a card per light (drag the ring
to dim, tap the bulb), plugs with live watts, the air purifier.

- **Hold-to-confirm** for anything that switches real hardware: a ring fills for 600 ms and names what
  will happen ("DESK OFF"). Slide away to cancel.
- **Never-switch devices.** My desk and workstation plugs show power only. The board can't turn
  them off, and the API layer refuses it too, so no future screen can either.
- **Album-art themes:** the Music card takes its colours from the cover.

| Light | Plugs | Music theme | Hold to confirm |
|---|---|---|---|
| ![](../homebot-bot/docs/ux-review/after/08_controls_light.png) | ![](../homebot-bot/docs/ux-review/after/08_controls_plugs.png) | ![](../homebot-bot/docs/ux-review/after/08b_music_theme_warm.png) | ![](../homebot-bot/docs/ux-review/after/07b_hold_ring.png) |

## 7. Cards and apps (2.3)

A small screen needs one rule for "how do I get out". Borrowed from watches: **cards** are glances (a
swipe goes home); **apps** (Cinema, Music, Colour) own every swipe, and you leave with the **BOOT key**
on the side or a swipe in from the left edge. A short press is back; a long press is home.

- **Cinema SKIP INTRO:** markers from the Cinema app's skip plugin show a 19×7.5 mm button, the
  biggest target on the board. Credits become NEXT EPISODE.
- **Colour spheres:** whites from candle to daylight, colours only for lamps that can do them (a test
  makes sure a whites-only bulb is never sent a colour).
- **Cinema took ~25 s to give the screen back** after closing a film. Traced to a remote plugin that
  keeps a target "online" for 45 s; the bridge now drops it in 12 s, and a one-line fix was proposed
  to the Cinema repo.

| Skip intro | Colour |
|---|---|
| ![](../homebot-bot/docs/ux-review/after/09_movie_skip_intro.png) | ![](../homebot-bot/docs/ux-review/after/09_colour_red.png) |

## 8. Let other people build one (2.4)

Until now the firmware had my Wi-Fi and API key compiled in. Making it installable by strangers was
its own project:

- **Settings at runtime** (stored on the board), with my values only as optional build-time defaults.
- **Install from the browser** with ESP Web Tools; Wi-Fi is sent over USB right after flashing
  (Improv). No toolchain, no config files.
- **Demo mode** when nothing is configured: sample lights, music, Mac stats and an agent, so every
  screen works on first boot.
- **Setup network** with a QR code on screen, and a settings page at `homebot-bot.local`. Secrets are
  write-only; once one is saved, the page needs an admin password or a 5 s press of BOOT.
- **Updates** by reinstalling from the site, uploading a file, or over Wi-Fi with the admin password.
- **GitHub Pages site** with the installer. GitHub Actions builds the public image on a clean machine
  and scans it for network addresses before publishing; locally, the image was checked against every
  private value (0 of 7 found).

**The security review that mattered.** Before going public, a review of the settings page found that
any web page I visited could have posted to `homebot-bot.local` in the background: changing the
server address while keeping the saved API key (so the board would send my key to someone else), or
uploading firmware. Fixes: requests must name the board itself (no DNS rebinding), cross-site POSTs are
refused, and a saved key is cleared whenever its server changes. Verified on the board: a cross-site
POST gets 403, a wrong host gets 400.

| Setup | Needs you | Cinema |
|---|---|---|
| ![](../site/screens/setup.png) | ![](../site/screens/needs-you.png) | ![](../site/screens/cinema.png) |

Also in 2.4:

- **Cinema without seek controls.** Seeking from a 36 mm screen was never good. Instead, a
  **double-tap on the cat dims every light that's on to 20%**, and the same double-tap (or the film
  ending) puts each one back to where it was. A single tap still pauses.
- **"Needs you"**: when an agent waits for input, a pulsing pill on home names it; a tap or BOOT
  brings that exact terminal forward. The companion now remembers which app each session runs in.
- A bug from before all this: tapping a pop-in never did anything (its children swallowed the tap).

## 9. Tap the side, not the screen

Touching a small screen mounted on a monitor is awkward. The board has a motion sensor, so: tap the
side of the board, or knock on the monitor behind it. Instead of guessing thresholds, the firmware
streams raw motion at **500 Hz over USB**, a recorder page guides one session (each gesture 5 times,
plus typing, mouse, desk bumps and screen taps as "noise"), and the analysis looks at the first few
milliseconds of every tap.

![Session timeline](journey/gestures/session-timeline.png)

- **A tap is unmistakable:** the weakest tap was twice as sharp as the worst noise (pressing the
  screen), and typing barely registers. **Zero false triggers.**
- **Where you tapped is in the first 6 ms:** left and right kick the board in opposite directions; a
  knock on the monitor throws it toward you. Top and bottom can't be told apart on the mount.
- **I knock twice without thinking:** every knock was "knock-knock", ~0.2 s apart.
- A rule-based classifier small enough for the board got **25 of 30** right. First to ship:
  **knock-knock on the monitor** and **tap left / right**.

The full study, with every graph: **[GESTURES.md](GESTURES.md)**.

### …and why it didn't ship

On the board, the taps worked first time. Then the touch screen went dead. The touch chip and the
motion sensor share one pair of I2C wires, and reading the sensor 500 times a second made the touch
chip drop out for ~4 s at a time, about 17 times in 5 minutes against once on the shipped firmware.
A day of hands-off soak tests ruled out the knocking, the gyro and the read rate. The sensor's own
built-in tap detector kept touch healthier but got left vs right right 0 times out of 10. Touch
matters more than taps, so taps were parked on a branch.

![Touch dropouts](journey/gestures/touch-dropouts.png)

What I'd tell myself: **test the whole board under the new load before polishing the feature.** The
first 40 seconds of the board test looked perfect.

Reading another project's support for this same board ([muse-gadget-sdk #247](https://github.com/facebookincubator/muse-gadget-sdk/pull/247))
paid off in two small ways: **night panel sleep** (always on by day; from 23:00 the panel itself sleeps
after 10 minutes untouched, never during a film or while an agent waits, and a touch only wakes it)
and the **I2C glitch filter** on the shared bus. Its real-time clock was skipped: with no battery it
forgets the time whenever USB does.

## 10. Agents 2.0 (2.5)

The agents screen could tell me *that* an agent finished, not *what it did*. So I still had to go and find the window to know.

![The list, one agent's result, and today's recap](journey/agents-2.png)

- **What it did.** Claude Code's Stop hook already carries the agent's final message, and agents open with the outcome, so the first
  sentence or two is the summary. No second AI needed. Keys, addresses, links and folder paths are stripped on the Mac first.
- **Today.** Runs, agent time, commits and files, with the 24 hours of the day around the rim. It pops up once in the evening.
- **Real limits or nothing.** The two arcs I had been looking at for days were token counts divided by a cap I had invented. Claude Code
  hands the true figures to a status line, not to hooks, so they show when one is set up. Otherwise the rim shows the day.

Two bugs turned up on the way. The board throws away any message over 1,536 bytes, so four long results would have blanked the
whole screen. And the hook script cut its input at 64 KB, so every time an agent wrote a big file, the update was lost.

---

## How it was built

- **Emulator first, board second.** Every UI change ran in the live emulator and the UX suite before
  it was flashed. The board is for confirming, not discovering.
- **Measure in millimetres.** Tap targets, stray-tap maps and redraw cost are numbers in a report, not
  opinions.
- **Ask, then build.** The design cycle, the questions log and "what do you actually use?" removed more
  code than they added.
- **Safety rules that never bend:** the board never approves an agent's action; hardware that matters
  needs a hold; some devices can never be switched from the board at all.
- **Public by default, private by construction:** secret scanning on every commit, a public build that
  can't read the secrets file, and a CI check on the published image.
- Built with Claude Code as a pair: design canvases, firmware, the emulator, tests, the site and this log.

## Numbers

| | |
|---|---|
| Screen | 466×466 round AMOLED, ~36 mm across (1 mm ≈ 12.8 px) |
| Firmware | ~2.1 MB of a 3 MB app slot (66%) |
| Full-frame push | ~32 ms; typical animated frame 3–6 ms (small areas) |
| UX checks | 101, none failing |
| Motion stream | 502 samples/s, ~0.002 g resting noise |
| Tap study | weakest tap 0.30 g vs worst noise 0.15 g; 25/30 classified; 0 false triggers |
| Touch dropouts (5 min, hands-off) | 1 on 2.4; 17 with 500 Hz sensor reads; 3 with the sensor's tap detector |

## For the blog post

- Hero image: [`site/img/og.jpg`](../site/img/og.jpg); home evolution: [`journey/home-evolution.png`](journey/home-evolution.png).
- Story arc: works → cute → *in the way* → design → measure → remove → let others build → security → gestures → the hardware says no → what did my agents do today?
- Gesture graphs: [GESTURES.md](GESTURES.md) (`journey/gestures/`), redrawn by `homebot-bot/tools/gestures/figures.py`.
- Rules: no price, don't call it a smartwatch ("a mini companion for my desk").
- Still to capture: a short video of SKIP INTRO and the double-tap dim on the real board, a photo of
  the board mounted on the monitor, the soak-test log scrolling as touch drops out (the "it worked for 40 seconds" moment).
