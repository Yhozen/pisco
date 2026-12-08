<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
# PISCO Play: the launcher's app

A window around the launcher's pages. The pages are served by `pisco serve` at `http://127.0.0.1:7472/launcher/`
([docs/spec/local.md](../../docs/spec/local.md)); this app is Electron (one file, `main.js`) and adds what a browser tab
cannot: its own window and icon, `pisco://` links, full screen at start, and a pisco that comes with it.

## What it does

- **Finds pisco**: the kit inside the app (`resources/kit/bin/pisco`), else `PISCO`, else this checkout's
  `target/release/pisco` (run from the repository), else `~/.pisco/bin/pisco`.
- **Finds or starts the server**: asks `GET /v1/version`. The same version as that pisco's `--version`: reused, and
  left running at the end. Nothing: starts `pisco serve` with `PISCO_LAUNCHER` set to the app's pages (the kit's
  `launcher/`, or the checkout's `cloud/apps/launcher/dist`), waits up to 15 s for it, and stops it when the app quits.
  Another version, or something else on the port: a page that says which to stop.
- **One window** on `/launcher/`, dark, no menu bar (macOS keeps Quit, Edit and Window, with no reload, close or
  zoom). Only pages of `http://127.0.0.1:7472` are shown in it and its frames. A link to another site, or a
  `window.open`, goes to the system's browser.
- **Links**: `pisco://play/<name>` opens `/launcher/game/<name>?then=play` and `pisco://install/<name>` opens
  `?then=install`. A name is `[a-z0-9-]+` or `@ns/name`; anything else is refused before the window moves. One instance:
  a link opened while the app runs goes to its window (`second-instance`; `open-url` on macOS). The app registers
  itself for `pisco://` when packaged; an AppImage also writes its own `~/.local/share/applications/pisco-play.desktop`
  (pointing at the AppImage) when it is missing, as nothing else would.
- **The player**: WebGPU on Linux (`enable-unsafe-webgpu`, Vulkan; on by default on macOS), sound without a click
  (`autoplay-policy=no-user-gesture-required`), full screen, pointer lock and keyboard lock allowed to the server's
  pages. Pages are cross-origin isolated (the server's COOP and COEP), as the player needs.
- **Keys**: F11 is full screen; `--tv` (or `PISCO_TV=1`) starts in full screen, on the controller mode
  (`/launcher/tv`). Everything else is the game's: with no reload, close or zoom in a menu, F5, Ctrl+R, Ctrl+W and Alt with the arrows (Doom strafes with it) reach the
  page and the window does nothing with them. Esc is the game's; held, the player gives the keyboard back
  ([docs/player.md](../../docs/player.md#the-keyboard)). Ctrl and the wheel do not zoom.

## From a checkout

```sh
cargo build --release -p pisco -p pisco-lifter            # the pisco it uses
(cd cloud && pnpm install && pnpm --filter @pisco-cloud/launcher build)   # the pages (or PISCO_LAUNCHER=<folder>)
cd launcher/shell && npm ci && npm start                  # npm start -- pisco://play/doom, npm start -- --tv
```

`npm ci` fetches no Electron program: `npm start` downloads it the first time (to `node_modules/electron/dist`).

## The smoke test

`test/smoke.mjs` runs the app in a real window, drives it over the DevTools protocol, and checks: the window from a
`pisco://` link, isolation and WebGPU, the links of a second instance, other sites kept out, the player's frame
(full screen, the gamepad), keys that do not reload, Doom's first frame and a screenshot, the server stopped on
quit, reused when it is there, and another version's error page. It installs doom (`pisco install doom --pull`, the
official image of this pisco's version) into a scratch `PISCO_HOME`, uses `test/stub/index.html` for the pages, a
port of its own, and WebGPU on SwiftShader (no GPU needed).

```sh
# on a desktop
node test/smoke.mjs
# with no screen: Xvfb, and a window manager for full screen (metacity, or any)
xvfb-run -a -s '-screen 0 1600x1000x24' sh -c 'metacity & node test/smoke.mjs'
# the packaged app instead of `electron .`
APP=dist/PISCO-Play-0.1.0-x86_64.AppImage xvfb-run -a -s '-screen 0 1600x1000x24' sh -c 'metacity & node test/smoke.mjs'
```

As root or in a container without user namespaces Electron needs `NO_SANDBOX=1`. An AppImage needs FUSE 2
(`libfuse.so.2`); `APPIMAGE_EXTRACT_AND_RUN=1` runs one without it, but each run extracts to the same folder and
removes it when it ends, so a second instance (a `pisco://` link) removes the first's files: the test fails then.
F11 is not checked: keys sent over the DevTools protocol do not pass through `before-input-event`.

## The app

`electron-builder.yml`: an AppImage for Linux x86-64 and an unsigned .dmg for macOS arm64, "PISCO Play",
`org.pisco.play`, the logo `docs/img/pisco.png` (256 px, scaled down only). Each carries a kit of pisco in
`resources/kit` (`build/kit` here), and the launcher's pages in the kit's `launcher/`: one copy, found by the kit's
pisco wherever it is started.

```sh
target/release/pisco kit launcher/shell/build/kit --launcher cloud/apps/launcher/dist   # from the repository
cd launcher/shell && npx electron-builder --linux AppImage --x64                       # dist/PISCO-Play-<v>-x86_64.AppImage
```

A .dmg is made on a Mac (`npx electron-builder --mac dmg --arm64`, with `build/icon.icns`); the workflow
`.github/workflows/launcher.yml` (by hand only) makes both, as artifacts. The kit there is built for musl, so the
AppImage runs on any Linux.

## Not done

- Signing and notarising. The .dmg is ad-hoc signed only: macOS says it cannot check the developer, and the person
  opens it from System Settings, Privacy & Security, "Open Anyway". The AppImage is not signed.
- Auto-update, Windows, an arm64 AppImage, an x86-64 .dmg.
- The AppImage runs Chromium with `--no-sandbox` (electron-builder's .desktop entry does, as an AppImage cannot carry
  the setuid `chrome-sandbox`); pages are only the local server's.
- A server started by the app and orphaned (the app killed with SIGKILL) keeps running from an AppImage's mount that
  is gone. The next start reuses it (same version) and it fails to serve its files. Stop it by hand.
- A build that needs Node (an app with `[warmup]`) runs `node` from the PATH: a Mac without Node cannot build those.
