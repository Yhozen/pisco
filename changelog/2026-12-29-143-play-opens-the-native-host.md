---
title: PISCO Play opens a ray traced game in a window of its own
---
Play on vkQuake's page now starts it on the native host, where the shadows are traced in hardware. The game has the whole
screen; the page says so, waits, and is as before when the game is closed.

- **A recipe says which games want it:** `[run] native = [<its arguments there>]`. Where PISCO has no native host, the game is
  played in the page as before. vkQuake is the first.
- **From a terminal:** `pisco run vkquake --window`.
- **vkQuake's image has its shaders.** `[shaders] translate` names its exe, and 72 of the 77 in it are translated when the image is
  built. The other five are named in the recipe as never used (`[shaders] without`); any other that fails stops the
  build. Until now the image had none, so its picture was missing in the page too.
- **On Windows** `pisco launcher` works: it opens PISCO Play in Edge or Chrome, from a kit made on Linux. Checked on Windows 11 with
  an RTX 5080: Play clicked in the page, 900 frames drawn with ray tracing in a window, the page back afterwards. Windows builds no
  games yet: an image built on Linux is installed from its folder (`pisco install <image folder>`).

What such a game saves is in PISCO's folder, not in the page's storage. The applications for Linux and macOS do not have the
native host in them yet.
