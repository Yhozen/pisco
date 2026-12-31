# What slows a port down (2026-12-27)

Written after the first days of [Gothic 1 Remake](gothic.md), so that the next game takes less. The figures are from the
logs of that port (one Apple M1 with 16 GB) and from GitHub, 24 to 27 December 2026. How the time of the people and
agents was split between these was not measured: the order below is a judgement.

## The brakes

| Brake | What the logs say |
|---|---|
| **The game is measured one run at a time** | 236 runs with a memory log, 2.1 minutes each at the median, about 11 hours in all. Two runs at once would disturb each other. |
| **Runs are lost** | 26 of the 236 were stopped because the machine ran short of memory. More were left out by hand: another program held a processor core, the power source changed, the machine slept, or a switch under test was not set. |
| **Small gains drown in the scatter** | The same page gave 9 to 20 frames over 90 ms in the same walk. Twelve walks could not show a change that takes 0.4 ms off a frame. |
| **Faults hide behind each other** | A game stops at its first fault, and the next one shows only when that is repaired. Gothic asked for 19 changes ([the list](gothic.md#what-it-asked-of-pisco)), and many showed only after the one before was in. |
| **Wrong guesses about speed** | Two of them cost 10 walks, then 6 walks and 48 turns of the camera, to be disproved. Both came from reading code and older logs, not from a measurement made to test them. |
| **The checks wait in one line** | The job `tests` took 53 minutes at the median (146 green runs of pull requests, 31 to 90). It ran 139 steps one after another, the longest 3 minutes. A pull request took 1.4 hours from open to merged at the median (118 of them), 3.9 for the slowest tenth. |
| **A whole build** | 21 minutes for Gothic's compile, after 63 seconds of lifting. Linking a new runtime to code already compiled takes 11 seconds, and most changes need only that. Five whole builds, 32 links. |
| **The tools are made again for each game** | 87 shell scripts start, steer and measure the last three games. None is in the repository. |

## The two wrong guesses

- **"The page forgets its bindings when the game streams."** Long frames made four times as many bind groups, which
  fitted. Counters showed that the bindings were thrown away once in nine frames, in long and ordinary frames alike. The
  long frames had more draws.
- **"Send the frame while the game still records it."** The page waited 16 ms for the game in nearly every frame. In the
  full view the graphics card was busy for about 60 ms of each frame, so there was nothing to win.

The second was answered by one run standing at that view, with the graphics card timed. Nobody had timed it there before.

## What to do in the next port

1. **Ask first, then guess.** From the first day: `&hitches=<ms>` ([a long frame, named](rendering.md#a-long-frame-named)),
   and the graphics card's time at a light and at a heavy view. If the card is the limit there, work on the page
   cannot shorten that frame.
2. **Time the part, not the walk.** A change of 1 to 3 ms is judged by the time of the function it changes, or by turning it on
   and off within one run at one view. Walks are for the end, to see that nothing got worse.
3. **Record frames and replay them.** `SW_GPU_CAPTURE` and `tools/gpu-replay.mjs` do that already, for our own small programs. A
   light and a heavy frame of each game would test a change to `web/gpu/` without the game, against every
   game before it. Such a recording holds the game's data: it stays on the machine of the person who owns the game (rule 4 of the
   [plan](plan.md#the-rules-a-change-follows)).
4. **Look for all the faults of one kind at once.** Before the first start: the functions the program names and the runtime
   lacks. When one shader form or one function is missing, look for its relatives too. This does not find everything: a game that
   packs its shaders shows them only as it runs.
5. **One kit for every game.** Start, steer, walk a fixed way, compare by turns, refuse a run on a busy or a sleeping
   machine, stop before memory runs out. It belongs in `tools/`, with the game's own part in a small file.
6. **Checks side by side, and only those that can fail.** The default steps in parts, and a short gate for changes that touch
   one recipe or the docs.
7. **Link, do not build.** Keep the compiled code of a game while the lifter and `rt/*.h` stay the same.
8. **Prefer an engine that is known.** Most of what Gothic asked for is in the runtime now, for every program. The next game
   on Unreal Engine 5 and Direct3D 11 should meet less of it. That is an expectation: no second one was tried.
9. **Look first for what the app brings to measure itself.** (Added 2026-12-30.) A benchmark of its own with fixed scenes, a
   way to start at a scene, a port of it elsewhere to compare with, its source if it is open. With [Horizon](horizon.md#what-having-the-source-gave)
   the repeatable benchmark was worth the most, and that needs no source.

## Where these stand

| | |
|---|---|
| 1 | in `main` since 27 December; the graphics card's time still needs scripts of the port |
| 3, 5 | not begun |
| 6 | under way |
| 2, 4, 7, 8, 9 | habits, nothing to build |
