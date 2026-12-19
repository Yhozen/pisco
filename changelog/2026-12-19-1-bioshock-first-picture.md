---
title: "BioShock Remastered's first pictures in Chrome: its logos and its main menu"
---
With the buffers' rings still cut by hand (the fix for the game's 50,176 constant buffers is another pull request's),
the game was run in headless Chrome on an Apple M1's GPU and on SwiftShader. It plays its logos' films and draws its
main menu over a film; the menu answers the keyboard and the mouse; a new game gets to its loading screen
(`docs/bioshock.md`). Four faults stood in the way, each now in a program of our own (`fixtures/d3d11-formats`,
`tests/run.sh d3d11formats`):

- **The page runs an app from a folder as Node does.** A name on `c:/` is read below the folder (a DLL lifted from
  `WINDOWS/system32` was not found). A file of more than 64 MiB is read by pieces of 1 MiB, as an image's is: the
  game's start made 141,353 requests and took 200 s; it makes 1,066 and takes 41 s.
- **A 32-bit app with more than 2 GiB runs in the page.** An address above 2 GiB reached the page's WASI and file
  functions as a negative number; the first wait of a thread whose stack was up there threw.
- **A render target of signed bytes** (`R8G8B8A8_SNORM`) is drawn into as it is where the device can
  (`texture-formats-tier1`, which the M1 has), and is made of 16-bit floats elsewhere. WebGPU refused it before.
- **A texture of alpha only** (`A8_UNORM`) reads as (0, 0, 0, alpha), through a swizzled view. It read as red, and
  the game's interface text was filled rectangles.
- `tools/run-chrome.mjs` says when the page's process ends, and stops, where it waited for its time-out.
