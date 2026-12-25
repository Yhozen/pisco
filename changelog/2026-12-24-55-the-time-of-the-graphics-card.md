---
title: A game that measures the graphics card gets the card's time
---

A Direct3D 11 game can ask when the graphics card reached a point in its work. PISCO answered with the processor's time,
so the work between two such points seemed to take no time at all. Unreal Engine measures the card this way when a game
starts for the first time, and chooses the game's settings by it: every computer looked faster than any there is, and got
the highest ones. The answers are now the card's own times, where the browser gives them.

- A game that has chosen its settings already keeps them: choose them again in its menu, or delete its settings.
- On a virtual clock, as in PISCO's scripted sessions, and in Node the answer is the processor's time, as before.
