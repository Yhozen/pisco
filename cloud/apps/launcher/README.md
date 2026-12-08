<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
# The launcher (PISCO Play)

A library of games on this computer, served by `pisco serve` at `http://127.0.0.1:7472/launcher/`. Client-rendered
with Effect UI: its data is local, so nothing is made at build time.

| Address | Is |
|---|---|
| `/launcher/` | the library, for a mouse: a game on this computer large, then rows by what a click takes |
| `/launcher/tv` | the controller mode: one row, the focused game's colours on the whole screen (the shell's `--tv`) |
| `/launcher/game/<name>` | a game, with its Play button; `mode=tv` in the controller mode's look |
| `/launcher/game/<name>?then=play` | the same, started at once (the store's "Play on this computer", `pisco://play/<name>`) |

## Commands (from cloud/)

```sh
pnpm --filter @pisco-cloud/launcher build   # into apps/launcher/dist, which pisco serve serves in a checkout
pnpm --filter @pisco-cloud/launcher dev     # Vite at /launcher/; /v1, /play, /images, /files, /net from the PISCO
                                            # running here (PISCO_LOCAL=<origin> for another port)
target/release/pisco launcher               # from the repository's root: the server, and Chrome on it
```

## End to end (by hand)

From the repository's root, after `cargo build --release -p pisco -p pisco-lifter` and the build above:
`node cloud/apps/launcher/test/e2e/run.mjs`. It starts `pisco serve` in a PISCO_HOME of its own and headless Chrome
(WebGPU on SwiftShader), and checks Doom to its first frame, hello32 through the chain (a test copy of the catalogue
in which it is a game), and a cancelled install leaving nothing.
