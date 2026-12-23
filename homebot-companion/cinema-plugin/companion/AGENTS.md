# Plugin `companion`: HomeBot Companion bridge (private plugin)

Lives in `data/plugins/companion/` (gitignored); the source of truth is `homebot-companion/cinema-plugin/`
in the HomeServer repo's ESP firmware branch. Server only, no UI.

- Needs plugin `remote`: it reads the cast targets' now-playing state through `remote`'s exported
  `registry` (`attachControllerStream` with an in-memory sink) and sends commands with `registry.sendCommand`.
  So only screens with the remote receiver on (default: the Mac desktop app) are seen.
- Dials **out** to the companion (`COMPANION_HOST`:`COMPANION_PORT`, default `host.docker.internal:8345`)
  over TCP, newline JSON, role `cinema`, `COMPANION_TOKEN`. No routes, so the login gate is never involved.
- Picks the target that is playing (then paused), sticky while it stays active; sends `np` on every change and
  `{"t":"np","state":"idle"}` when nothing plays. Commands accepted: pause, resume, seek {timeMs}, setVolume {volume}, next.
- Tests: `node --test test/*.nt.js` (bridge logic with a fake registry and a real local socket).

**Moved:** the plugin now lives in the cinema repo (`plugins/companion/`), which adds the player's Home panel
(the `home` message in `companion.py`). This copy is old and is not loaded once the repo plugin is deployed.
