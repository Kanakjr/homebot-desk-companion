# UI v2 mockups

Interactive canvases (open while signed in to Claude as Kanak):

- **Pumpkin board UI mockup**: https://claude.ai/artifact/FUJbhdBTgcJbbGyhRK64tQ
  Row 1 = v1, row 2 = the v2 concepts.
- **HomeBot context-aware screen concepts**: https://claude.ai/artifact/V4L4W26afjhyKiNUACThyk
  The context engine, scene families and the gesture map that fed the design.

Local copies of their source files (copied 2026-12-18) are here for reference. They are
`.dc.html` design-canvas boards: they need the canvas runtime (`support.js`, the `Cat` import) to
render, so view them through the links above; read them for exact colours, radii and behaviour
(the `<script type="text/x-dc">` block holds each prototype's logic).

## `canvas/` (Pumpkin board UI mockup)

| File | Board | Status |
|---|---|---|
| `Orbit.dc.html` | Concept 1 · Orbit | **Chosen: the default face** |
| `Deck.dc.html` | Concept 3 · Context deck | **Chosen: the deck and context switching** |
| `Crew.dc.html` | Concept 6 · Crew (your AI agents) | **Chosen: the card when agents run** |
| `Liquid.dc.html` | Concept 2 · Liquid | not chosen |
| `DayDial.dc.html` | Concept 4 · Day dial | not chosen |
| `Planets.dc.html` | Concept 5 · Process planets | not chosen |
| `Main.dc.html` | Pumpkin home screen prototype | v1, built on `pumpkin-home-ui` |
| `Cat.dc.html` | Pumpkin (component) | the cat used by every board |
| `canvas.json` | board layout | |

## `context-concepts/` (HomeBot context-aware screen concepts)

| File | Board | Used for |
|---|---|---|
| `Main.dc.html` | Context engine | signals, "who wins the screen" priority, a weekday scene by scene |
| `Gestures.dc.html` | Gesture map | one gesture language across scenes |
| `Claude.dc.html` | D · Claude watcher | agent states, "needs you" flow, read-only guardrail |
| `Pumpkin.dc.html` | B · Pumpkin pop-ins | peek / alert / celebrate / sleep, rate limits |
| `MacPulse.dc.html` | A · Mac Pulse | build watcher, network & disk ideas |
| `Focus.dc.html` | C · Focus and meetings | Meeting card, countdown, focus timer |
| `Media.dc.html` | E · Media and night | Film, Music, Night clock (burn-in rules) |
| `Home.dc.html` | F · Home glance | House scene, long jobs, Morning brief |
| `canvas.json` | board layout | |

The v1 UI as it runs today is rendered by the simulator in `../../ui-v1/screens/`
(`sheet.png` shows all screens).
