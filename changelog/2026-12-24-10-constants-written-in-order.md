---
title: Fewer, larger writes to the graphics card in Direct3D 11 games
---
A game's small numbers for each thing it draws are now put in memory in the order the game writes them. They go to the
graphics card in fewer pieces: in one place of Shadow of the Tomb Raider 1,269 a frame, where it was 3,263.
