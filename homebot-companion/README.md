# HomeBot Companion

Coding agents: see [AGENTS.md](AGENTS.md).

The hub between the round AMOLED board (`../homebot-bot`, movie mode) and the cinema player.
A small stdlib Python service on the HomeBot Mac, under launchd.

```
cinema app (Docker)                    Mac (launchd)                   board (Wi-Fi)
plugin "remote" registry  --cinema-->  companion.py :8345  <--board--  homebot-bot movie mode
  (cast screens' state)   <--cmds----    | ambience (dry run)            (cat, ring, controls)
                                         v
                                       HomeBot core :8321 (lights, purifier)
```

- **Protocol:** one TCP port, newline-delimited JSON. It is described at the top of `companion.py`.
  The board and the cinema plugin both dial out to it.
- **Auth:** separate random tokens for the board and the cinema. They work only here, so movie mode
  does not need HomeBot's all-powerful API key.
- **Discovery:** Bonjour `_homebot-companion._tcp` via macOS `dns-sd`. The board tries the HomeBot host first.
- **Ambience:** dim on play (10%), up a little on pause (30%), back up when the film ends (80%),
  and optionally the purifier to silent while a film plays. It is **off (dry run, log only)** until
  `AMBIENCE=on` and `AMBIENCE_LIGHTS` are set in the installed `.env`.

## Install

```bash
make test          # hub tests
make install       # -> ~/HomeServer/Apps/homebot-companion, .env with fresh tokens (once), launchd
make status        # running? last log lines
cd ../homebot-bot && make secrets && make flash   # copies the board token into secrets.h
```

The cinema side is a private plugin (`cinema-plugin/companion`). `make cinema-plugin` copies it into
the cinema's `data/plugins/` and turns it on with the cinema token. It loads when the cinema
container restarts (about 10 s outage): `~/HomeServer/homeserver.sh restart homebot-cinema`.
It needs plugin `remote`, and it sees only screens with the remote receiver on (by default the
Mac desktop app).

## Testing without the cinema app

```bash
python3 fake_player.py --minutes 128 --at 49        # a made-up film; the board goes into movie mode
python3 fake_player.py --series --minutes 45 --at 43  # an episode near its end: "Next episode" chip
```

Port 8345 was picked because 8330 (imggen) and 8340 (a container) were taken.

## Mac health for the board

While a board is connected the hub sends `{"t":"sys","cpu","ram","disk","therm"}` every 5 s,
stdlib only: CPU from `ps`, RAM from `kern.memorystatus_level`, disk used on
`/System/Volumes/Data`, and macOS's thermal state (0-3) from NSProcessInfo. Apple Silicon has no
root-free temperature in degrees, so the board's "Temp" ring shows the thermal state.

## Your coding agents on the board

`python3 scripts/install_claude_hooks.py` previews the Claude Code hooks (add `--apply` to install; it makes a backup). With them the
board shows who is working, who needs you, and **what each finished agent did**: the opening sentence or two of its final
message, with secrets, addresses, links and folder paths taken out. The board can bring a session's window forward. It can't approve anything.

- **Today:** runs, time, files and commits, counted locally in `agents_today.json`. An evening pop-in shows the total once a day
  (`RECAP_HOUR=19` in `.env`, `-1` turns it off).
- **Plan limits (optional):** Claude Code hands the real 5-hour and weekly figures to a status line, not to hooks.
  `bin/hb-statusline` passes them on; its header says how to turn it on. Without it the board shows the day ring instead of guessing.
