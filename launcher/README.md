<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
# PISCO Play: a launcher for games

PISCO runs more than games: Linux programs, a Linux machine, Android apps. The store
([pisco.rccpr.tech](https://pisco.rccpr.tech), `cloud/apps/store`) is written for all of them. PISCO Play is for a
person who only wants to play: a library of games, one button that gets a game and starts it, a controller, full
screen, no terminal. It is a proof of concept ([PLAN.md](PLAN.md)).

It is a client of `pisco`, as the store is, and changes none of the three contracts they share:

| Contract | Says |
|---|---|
| [the catalogue](../docs/spec/catalogue.md) (`index.json`) | which apps there are, which are games (`type`), what each needs, how far it is checked |
| [the local API](../docs/spec/local.md) (`pisco serve`, `127.0.0.1:7472`) | what is installed, installs with their steps as events, Steam's games, the token |
| [the player's messages](../docs/player.md) | the player in a frame: its states, the keyboard, saves, the end of a run |

```
            the catalogue (index.json)
                     |
   the store  -------+--------  PISCO Play
   (any browser)               (its own window: Electron)
        | "Play on this computer"     | /v1 (token), events
        | pisco://play/<app>          | the player in a frame, /play/<v>/?app=
        +----------->  pisco serve  127.0.0.1:7472  <-  pisco
```

## Its parts

| Part | Where |
|---|---|
| the pages (Effect UI) | [cloud/apps/launcher](../cloud/apps/launcher), served by `pisco serve` at `/launcher/`: the same origin as the player and the API |
| what it shares with the store's library (S5) | [cloud/packages/local](../cloud/packages/local): the local API's client, a build's steps, its progress view |
| the window | [launcher/shell](shell): Electron, which starts or finds `pisco serve` and owns the keys and `pisco://` |
| without the window | `pisco launcher`: the same pages in Chrome's app mode. On Windows `pisco-play.exe` starts it from the Start menu ([docs/images.md](../docs/images.md#installing-pisco)) |
| for a controller | `/launcher/tv` (the window's `--tv`): one row, the buttons named on screen ([docs/design/launcher/](../docs/design/launcher/README.md)) |

## One click

| From | Click | What happens |
|---|---|---|
| the store, an app we publish | Play | it runs in the tab (rung 1) |
| PISCO Play, an installed game | Play (or A) | the player, full window |
| PISCO Play, a game not installed | Play | it asks before it downloads from a game's maker, installs, builds with its steps shown, then starts |
| PISCO Play, a game in your Steam library | Play | the same, the game's folder found in Steam (`GET /v1/steam`) |
| the store, any game | Play on this computer | the store finds PISCO here and opens `/launcher/game/<app>?then=play`; `pisco://play/<app>` opens the app |

## Rules

- **Games only** (`type = "game"`). Everything else stays in the store and in `pisco`.
- **Nothing for one game.** A game that needs something is fixed in its recipe or listing, never with a special case
  in the launcher or in `pisco`.
- **Title cards**, never art of a game we do not build (`docs/spec/catalogue.md`).
- **No accounts, no analytics.** A person's file never leaves the computer.
