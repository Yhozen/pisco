---
title: Games that ask the GPU what can be seen run faster
---
Many Direct3D 11 games ask the GPU how much of a thing can be seen and leave out what is hidden. While such an answer was
on its way, the page read no more of the game's work, so the page and the GPU took turns. Now the page reads on.

On an M1 in Chrome, BioShock Remastered went from 44 to 53 frames a second at the dock of Rapture, its slowest place,
and from 83 to 118 on the way into the lighthouse. A frame is also on its way for less time: 28 ms from the game's present to the
picture being drawn at the dock, where it took 49.

A game built before this goes on working, at the speed it had: both the game's module and the page have to be new.
