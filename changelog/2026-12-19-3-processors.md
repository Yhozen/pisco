---
title: "A recipe says how many processors Windows reports; BioShock Remastered's first level starts"
---
A new game in BioShock Remastered drew its loading screen for 20 s, then presented nothing more: all of its threads
were waiting. The game starts its four task threads only when Windows reports more than one processor, but the first
time it hands them a task it does so whatever it was told, and its main thread waits for that task without a
time-out. Every app was told of one processor.

- **`cpu.processors`** in a recipe, 1 to 32: what `GetSystemInfo`, `GetNativeSystemInfo`, `GetProcessAffinityMask`,
  `SetThreadAffinityMask` and `GetActiveProcessorCount` of the two Windows bases report. One when the recipe says
  nothing, as before; never the host's own count, so an app does the same on every host. It changes what the app is
  told, not how its threads run.
- **BioShock Remastered's recipe says four.** Its first level loads and its opening plays in Chrome on an Apple M1's
  GPU: the film in the plane, the title, the sea from under water, then the surface with the hint "Press W, S, A
  and D to MOVE" at 60 to 70 frames a second (`docs/bioshock.md`). Much of that last scene is not drawn: WebGPU
  refuses three things there.
- `fixtures/win32api` prints what the five functions say; its second recipe says four (`tests/run.sh win32api`).
