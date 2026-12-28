---
title: What a stop waits for
---

A game that runs well can still stop now and then. The page can now say why. With `&hitches=100` in its address it writes
a line to the browser's console for each frame that took 100 ms or more, with what it waited for: the shaders, their
compilation, an answer of the graphics card, the game itself, and the files its threads were reading meanwhile. Without the
option nothing is timed.

Two waits are shorter:

- **Shaders are translated at once.** A Direct3D 11 game gives the page its shaders, and the page translates those it has
  no translation of. It asked the server for a ready translation first, two requests a shader, and the picture waited for the
  answer. Now it asks only for a shader it cannot translate. In `fixtures/d3d11-pipes`, with 104 shaders and none beside
  the program, that is no request where it was 208.
- **Compute shaders are compiled together.** They were compiled one after another, each when its turn came. Now
  the page looks ahead for them, as it does for the others. 12 new ones in one frame, with each compilation held back by
  400 ms: the longest time without a new picture was 5.1 to 5.2 s, and is 0.6 s (five runs each, by turns).

With nothing held back and the files on the same machine, that small program shows no gain from the two: 0.28 to 0.44 s
before, 0.29 to 0.39 s now (five runs each, all of these drawn by the CPU, with SwiftShader).

A longer play can be handed on, so that the next player's page compiles ahead what this one met. `swSavePipelines()` in the
console saves the list of what the page compiled, without any of the game's shaders in it. `tools/pipelines-record.mjs`
makes one list of several, for a recipe to ship, and names the shaders that still need a translation beside it.

In Gothic 1 Remake's demo, with its files on the same machine (Apple M1), the waits for compute pipelines while it loads
are 1.3 to 1.7 s in all, and were 2.1 to 3.3 s (6 and 8 runs). A walk through its valley is no smoother: 21 to 25 frames
took over 90 ms, and 11 to 29 before (five runs each). There the log puts most of a long frame down to the page's own work.

`tests/run.sh stops` runs these in Chrome through a server that answers late.
