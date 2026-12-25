---
title: Shadow Warrior Classic Redux builds, and starts as far as Steam's question
---

`pisco install shadow-warrior-classic-redux` builds the 2013 edition of Shadow Warrior from the folder your Steam
installs, with Microsoft's C++ runtimes fetched from Microsoft. The game then starts, and asks Steam whether it may run.

- **Not played yet.** The game was run here only as far as that question, on a computer without Steam, where it says so
  and ends. What comes after was tried with programs of our own that call what the game calls.
- **Windows x86** gained what SDL 2 asks for: raw input, cursors and icons made from bits, the display's modes and
  monitors in their wide forms, files dropped on a window.
- **OpenGL** gained `glPushAttrib`, `glPopAttrib` and `glGetTexImage`, and its buffers follow a window that changes its
  size. Every value the test reads back in Chrome is the one worked out by hand from OpenGL's rules.
- **Recipes**: a cabinet step reads any of the recipe's inputs, `run.cwd` says the folder a program starts in, and a
  folder input may name whole folders.

Game controllers do not work in it yet.
