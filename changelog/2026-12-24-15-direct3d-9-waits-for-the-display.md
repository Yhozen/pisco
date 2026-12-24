---
title: "Direct3D 9: a present waits for the display"
---
A Direct3D 9 game that asks to be held to the display now is: `Present` waits for the vertical blank by the
presentation interval of the game's device. Nothing held it before.

- **San Andreas's menu** drew 6,000 to 7,200 frames a second on a GPU, and 9,000 with none. It draws 60, and takes 6%
  of a core where it took more than one.
- **San Andreas with its frame limiter off** asks for no wait, and ran as fast as the machine let it. Its recipe now
  forces the wait (`[quirks] vsync = "forced"`): 60 frames a second in its streets, where four cores gave 95 to 100.
  With the limiter on it is the game's own 26, as before.
- **Its loading screens take longer**: they draw a frame for each piece loaded, and the game asks for those to be
  held to the display too. About 5 s where it was 1, before the menu and before a new game.
- **`TWO`, `THREE` and `FOUR`** wait for that many blanks; `IMMEDIATE` for none. `pace=off` waits for nothing.
