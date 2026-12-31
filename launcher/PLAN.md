<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
# PISCO Play: the proof of concept

Decided with the owner (2026-12-08): the window is Electron, its own Chromium (WebGPU, sound without a click, the
keys the game's); the launcher is built first, and what the store's library (S5) also needs is written once
(`cloud/packages/local`).

Status (2026-12-08): L0 to L5 done in this sandbox, and the `.dmg` on the owner's Mac (Narbacular Drop from one
click, playing at 274 s); what was measured is in [docs/research/launcher.md](../docs/research/launcher.md). A real
controller is the owner's.

| # | What | Passes when |
|---|---|---|
| L0 | this folder: what it is, its contracts and rules; the store's question answered | the docs say it |
| L1 | `pisco serve` serves the pages at `/launcher/`; `pisco launcher`; `pisco kit --launcher` | `tests/run.sh store` (5b): `/launcher/` and a path below it, isolated |
| L2 | `cloud/packages/local`: the local API's client, a build's steps from its events, the progress view | Stories on a real install's events; `pnpm check`, `pnpm test` |
| L3 | `cloud/apps/launcher`: Library, a game, getting it, playing; the one-click chain; a controller | Scenes and Stories; in headless Chrome against `pisco serve`, Doom from one click and an install with its steps |
| L4 | `launcher/shell`: the Electron window, `pisco://`, the keys | under Xvfb: isolated, WebGPU, Doom draws, a `pisco://` address lands |
| L5 | an AppImage and a `.dmg`, a workflow that makes them by hand; the store's "Play on this computer" | the AppImage runs here; the `.dmg` on the owner's Mac; a controller not yet |
| L6 | a look of its own ([docs/design/launcher/](../docs/design/launcher/README.md)): the library for a mouse (A), the controller mode at `/tv` (B, the shell's `--tv`), title cards from the listings' `[card]` | Scenes and Stories for both modes; the end-to-end run in headless Chrome; the shell's smoke test with `--tv` |

## Not in the proof of concept

- A controller for games that take only keys and a mouse (a listing key, mapped by the shell); a keyboard on screen.
- Saves as files for every host: a save made in Chrome (`pisco open`) is not in PISCO Play's window, which keeps its
  own storage.
- Games added to Steam (Steam Deck's gaming mode), signing and notarising, updates.
- An application for Windows. There, `pisco launcher` of a Windows kit opens the same pages in Edge's or Chrome's app mode, and
  plays what is installed; it builds nothing, as the lifter is not built for Windows ([docs/images.md](../docs/images.md#the-kit)).
  `packaging/install.ps1` puts it in the Start menu, and the pages list what has to be built apart, with what to run in WSL.
- The native host ([docs/native-host.md](../docs/native-host.md)) on a Mac, where it has a window from a checkout, and its add-on in the
  applications' kits. Where the add-on is there, Play opens a game whose recipe has `[run] native` in a window of its own
  (since 2026-12-29), and the page waits for it.
- Artwork made for each game, in place of the cards' motifs.
