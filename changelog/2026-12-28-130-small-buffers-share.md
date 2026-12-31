---
title: The page stops half as often to clean up after a game
---
Some games make a hundred tiny buffers for every frame and throw them away again. Each was a buffer of the graphics card's
own, and what was left of them made the browser stop for a moment every ten seconds. They are parts of larger buffers
now. In Gothic 1 Remake's demo those stops are half as many.
