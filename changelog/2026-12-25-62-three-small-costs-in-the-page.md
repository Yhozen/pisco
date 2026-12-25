---
title: Three small costs in the page, taken out again
---

A review of the changes made for Gothic 1 Remake found three places where the page did more than it had to for other
games.

- **The first run after an update.** The page keeps the shaders it translated, and begins again when its translator
  changes. In that one run it prepared almost nothing ahead: one part of it had no translations, and the other left the
  shaders to the first. The second now takes them. In `fixtures/d3d11-pipes`, 40 of 100 pixel shaders are compiled ahead
  in such a run, as many as in a first one, where it was none. No draw of the fixture then used one of the 40 (on
  SwiftShader they were ready too late); what a game gains was not measured.
- **Each binding of each draw** was asked whether it is one that only shaders with typed buffers have. It is asked only
  when nothing kept answers for the binding. In a loop of the same shape in Node on an M1, not the page itself, 2,270
  draws of 15 bindings take 1.0 ms where they took 1.7.
- **Buffers without an address**, which Direct3D 9 and OpenGL games have, were kept in the list of addresses, where
  nothing looks for them. 5,000 of them destroyed, oldest first, took 30 ms, and 1,000 took 1.2. Now they take nothing.

`tests/gfx/d3d11-pipes.sh` runs the first case in Chrome, and fails without the change.
