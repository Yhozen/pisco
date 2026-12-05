---
title: Doom fires with the mouse, and its controls are checked by what the game does
---
Doom's shooting was measured by the game's own state (ammunition, the weapon, the player's angle) with real browser
input. Ctrl, a gamepad's B and its right trigger fired before this change, and had since the first commit. A click
and the mouse's motion did nothing, because the console's GameInput had no mouse.

- **The mouse in console apps**: GameInput answers mouse readings (buttons, motion, wheel). A click on the picture
  takes the pointer, the left button fires and the mouse turns. Esc gives the pointer back.
- **One keyboard and mouse for every Windows app**: a console app reads the same state as desktop apps, so sessions
  now play on the console runtime too. A mouse button held when the page loses the focus is released now; before,
  it stayed down in desktop apps.
- **`-modern`** for Doom: W S A D, E, and the mouse only turns. The classic keys stay the default.
- **Checked**: `tests/run.sh doominput` plays two sessions in Node, then real input in headless Chrome. Native
  doomgeneric, given the same events, plays the same game. The details are in
  [docs/input.md](https://github.com/Yhozen/pisco/blob/main/docs/input.md).
