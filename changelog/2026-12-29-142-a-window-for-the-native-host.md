---
title: a window for the native host, so vkQuake is played with ray traced shadows
---
The native host draws with hardware ray tracing, and until now it drew where nobody sees it. With `SW_WINDOW=full` it has
a window: the picture, the keyboard, the mouse and the sound of a game, with no browser.

- **Played on an RTX 5080 laptop:** vkQuake full screen at 2560x1600 with its ray traced shadows: 171 frames a second
  over its first five seconds, the loading counted in. A new game was started, walked in and shot in with real key presses.
- **The same input as the page's.** Keys and mouse go into the app by the code the page uses (`web/browser/input.js`).
  A small program of our own says each key, button, wheel turn and motion it is told: 17 lines on Windows 11, and the same
  17 in pisco's window with the same input.
- **Closing the window closes the game:** it is told as Windows tells it, so vkQuake writes its settings first. One that
  takes no notice is ended after five seconds.
- **The sound** goes from the game's mixer to the sound card with no JavaScript between, by the rules the page's player
  has; the same 16 checks run on both. On Linux there is no sound yet.
- **The screen's real size and refresh** are told to a 64-bit Windows game in such a window: 2560x1600 at 240 Hz here, where
  it used to be told of 1920x1080 at 60.

Direct3D 12 shows in it as Vulkan does. macOS has no window yet. PISCO Play still plays every game in its own Chromium: starting one on
this host from there is the next step (`launcher/PLAN.md`).
