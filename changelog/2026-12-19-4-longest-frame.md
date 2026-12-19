---
title: "A recipe can hold the clock between two frames; BioShock Remastered's player no longer drowns"
---
In four of six runs in Chrome, BioShock Remastered left its first level for the main menu about when its opening
reached the surface. The player had drowned, as players report of this release on some Windows PCs. The game counts
no more than about 67 ms of its own time for a frame, while its opening's camera follows the real clock: after
frames longer than that, the player has not risen as far as the picture. In Chrome the long frames were those in
which pipelines are made.

- **`[quirks] longest_frame = <ms>`** in a recipe, 1 to 1000, for the two Windows bases: on the host's clock no more
  than that passes for the app between two presented frames. What a frame took beyond it did not pass, on any
  clock the app reads (`QueryPerformanceCounter`, `GetTickCount`, `timeGetTime`, `GetSystemTimeAsFileTime`, `rdtsc`
  and what reads them), which move together and never go back. The sound is mixed by the same clock, so a film's
  picture stays with its sound; while the clock stands the sound stops. What the frame thread sleeps or waits out
  by its own time-out still passes. Without the quirk nothing changes, and on a virtual clock it does nothing
  (`docs/spec/platforms/windows.md`).
- **BioShock Remastered's recipe says 50.** In Node, with every present after the plane's film slowed by a local
  trial: at 80, 143 and 275 ms a frame for 30 s the game left the level 37 s after the film without the quirk, and
  stays in it with it (`docs/bioshock.md`).
- `fixtures/longest-frame` presents frames and reads four clocks around five long ones, with the quirk and without,
  as a 32-bit program and a 64-bit one
  (`tests/run.sh longestframe`).
