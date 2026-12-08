---
date: 2026-12-08
status: proof of concept (L0 to L5), done in this sandbox and on the owner's Mac; a real controller is the owner's to check
measured:
  machine: a cloud VM, Linux x86-64, headless Chrome and Electron 45.6.1 under Xvfb, WebGPU on SwiftShader
  pisco: 0.3.0, with L1
  mac: an M1, macOS 26.6.2, 8 cores, the .dmg from run 47971011691, WebGPU on Metal ("apple metal-3")
---

# PISCO Play, a launcher for games: what the proof of concept showed

The question (the owner, 2026-12-08): does a frontend made only for games, an app like RecompLauncher on top of
`pisco`, make sense, and how does it fit with the store and with one click? [launcher/README.md](../../launcher/README.md)
says what it is; this page says what was built and measured.

## What was built

| # | What | Where |
|---|---|---|
| L1 | `pisco serve` serves the launcher's pages at `/launcher/` (an address with no file is its page; a missing file with a dot is `404`); `pisco launcher` opens them in Chrome's app mode; `pisco kit --launcher` carries them | `crates/pisco/src/serve.rs`, `kit.rs`, `main.rs`; `docs/spec/local.md` |
| L2 | `@pisco-cloud/local`: the local API's client (`Local`), an install's events decoded, a build's steps from them (`BuildSteps`), the progress view (`BuildProgress`), the store's version probe moved here | `cloud/packages/local` |
| L3 | the pages: Library (installed, then Ready, Free from its maker, In your Steam library, Needs your file), a game, the one-click chain as one tagged union, a controller's focus as a pure function | `cloud/apps/launcher` |
| L4 | the window: Electron 45.6.1, which finds or starts `pisco serve`, owns the keys, and takes `pisco://play/<app>` and `pisco://install/<app>` | `launcher/shell` |
| L5 | an AppImage (built here) and a `.dmg` (configured), a workflow that makes both by hand; the store's game pages say "Play on this computer" when PISCO answers here | `launcher/shell/electron-builder.yml`, `.github/workflows/launcher.yml`, `cloud/apps/store/src/local/PlayOnComputer.ts` |

## Measured

| What | Result |
|---|---|
| Doom, installed, from Play in the launcher (headless Chrome) | first picture 2.4 to 2.5 s by the player; 2.8 s from the click to the launcher showing it |
| hello32 through the chain (install, its steps shown as they came, run) | exit 0, 2.1 s from the click |
| an install cancelled midway | the job `cancelled`; nothing of it in the store, nothing left in `tmp/` |
| the Electron window (stand-in pages), from a `pisco://play/doom` link | the page's first script 0.44 to 0.48 s after launch; isolated, WebGPU; Doom's first frame 2.1 to 2.3 s |
| the Electron window with the real pages, `pisco://play/doom` | Doom running 5.2 s after the app started, its first picture at 3.3 s |
| the AppImage | 125 MiB (130,898,497 bytes); its page's first script 2.2 s after launch (the mount); Doom's first frame 2.2 to 2.3 s |
| the `.dmg` (arm64), made by `launcher.yml` on GitHub's macOS runner (run 47971011691, 2026-12-08) | 124,272,668 bytes, the artifact `pisco-play-macos`; it mounts, the app is signed ad hoc, 273 MB unpacked |
| the `.dmg`'s app on the Mac, opened from a scratch folder with `PISCO_HOME` set | its server answered 0.7 s after launch; the page isolated, WebGPU on Metal |
| Narbacular Drop from one click on the Mac, nothing of PISCO there before | consent, then the download and its check; unpacked by about 16 s; the compiler (wasi-sdk, 596 MB on disk) from about 20 s to about 237 s; compiling from about 248 s; playing at 274 s (the job 267 s), its first picture 1.6 s after start |
| what that left on disk | 1.1 GB in the scratch folder: the compiler 596 MB, the cache 81 MB, the app 50 MB, the input 27 MB, the `.dmg` and the app |

Checks: `tests/run.sh store` (5b: `/launcher/`), `tests/run.sh launcher` (the window, 23 checks), `pnpm test` in
`cloud/` (169), `node cloud/apps/launcher/test/e2e/run.mjs` (the three runs above).

## What it answers

- **Yes, it makes sense, and it is small.** The launcher is a second client of the catalogue, the local API and the
  player's messages; none of them changed. `pisco` gained one folder to serve.
- **The store's rung 2 is answered for games**: an app of its own. The store's library for everything else (S5)
  takes the same client and progress view from `cloud/packages/local`.
- **Electron is the host for now.** It is the browser host packaged: WebGPU on Linux without a flag, sound without a
  click, F5, Ctrl+W and Alt with the arrows given to the game. The native host (`docs/hosts.md`, option 4) would plug in
  under the same window, per game, once measured.

## Not checked

- A real controller (only the pure mapping is tested; the polling never ran with a pad).
- A clean Mac: the one used already had Python 3, git and Node, so what a Mac without them lacks for a build is not
  known from this run.
- The consent screen and "Needs your file" against a real download or a Steam copy: Scenes only.
- F11: a real key through X (XTEST, under Xvfb with metacity) reaches the shell's handler, which turns full screen on and
  off; the window's size under that window manager was not seen to change. `--tv` starts full screen.

## Found on the way, for later

- **The first game waits on the compiler.** On the Mac, 217 of the 274 s went to getting wasi-sdk; the second game
  built there skips it. A prebuilt image for a game whose input is free would skip the build entirely.
- **A job's events are a count** in `GET /v1/jobs`; a step's seconds are only in the install's own stream.

- **Saves are per window.** Electron keeps its own storage, so a save made through `pisco open` in Chrome is not in
  PISCO Play. Saves as files under `~/.pisco/saves`, for every host, fix it.
- **A server left by a killed AppImage.** Its files were in the AppImage's mount, which is gone; the next start sees the
  same version and reuses it. `GET /v1/version` could say the server's process, so the shell can tell.
- **Node for `[warmup]` builds.** A build with `[warmup]` runs `node` from the PATH; the app could offer its own
  Electron as Node if `pisco` took a setting for it.
- **Only Doom takes a gamepad** among the eight games: a controller for games of keys and a mouse is a listing key and
  a mapping in the shell, the next step for a sofa.
