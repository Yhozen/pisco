---
title: the page runs an app from plain files, and can be embedded
---
The page that runs an app can now be served by any web server, and put in a frame of another page that it talks to.

- **An image as plain files**: `node tools/web-export.mjs <out> <image>...` writes each image's documents and code
  below `images/<app>/<version>/`, its drive as `drive.json`, each of its files once below `files/sha256/` (named
  by their hash, so they never change and are shared between apps and versions), and the page below
  `play/<version>/`, which runs `?app=<app>` ([docs/spec/image.md](https://github.com/Yhozen/pisco/blob/main/docs/spec/image.md#an-image-over-http)).
- **Smaller and cached**: `tools/serve.mjs` compresses what shrinks and answers ranges. Doom's click fetches 31.3 MB
  of files, 9.9 MB sent; its first picture came 2.0 s after the click from a server on the same machine, 0.9 s the
  second time (headless Chrome, WebGPU on SwiftShader, 4 cores).
- **The player, to embed** ([docs/player.md](https://github.com/Yhozen/pisco/blob/main/docs/player.md)): `&embed=1`
  shows only the screen or the terminal; it tells the page around it its state (checking, fetching with the bytes
  its workers read, compiling, starting, running), its first frame, a save, its exit or a crash with a report to
  copy, who has the keyboard, and takes `start`, `stop`, `restart`, arguments, mute and volume.
- **Nothing fetched before a click**, and a browser without WebGPU is told so before the app is fetched.
- **Esc**: a short press is the app's; held for a second it gives the keyboard back.
