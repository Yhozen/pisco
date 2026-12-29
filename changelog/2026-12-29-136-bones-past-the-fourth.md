---
title: Bodies, cables and everything else with more than four bones
---
In Metro Exodus the dead bodies on the ice and the cables over the street were missing, and grey smudges lay in their place. They are
there now, on Direct3D 11 and on Direct3D 12.

- **What was wrong.** A shader says how large its table of numbers is. The game's say 4 bones and read all of a body's. Windows lets them,
  and the page's language for shaders does not. Tables read that way are now as large as Direct3D's largest, for every app.
- **It is checked against Windows.** A small program of ours reads 25 rows in two kinds of shader, on Windows 11 and here: the same.
- **It costs nothing that we can measure.** The same minute of the game runs at 39 frames a second, as before.
- Shaders with more than 16 inputs a vertex are drawn too, where the graphics card allows it.
