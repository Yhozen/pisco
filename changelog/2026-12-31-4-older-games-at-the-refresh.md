---
title: "Older games' frames wait for the display's own refreshes"
---
In a page, Direct3D 9's `Present`, DirectDraw's `Flip` and `WaitForVerticalBlank`, DXGI's `WaitForVBlank` and a .NET game's
swap interval waited by a 60 Hz clock. It drifts through the display's refreshes: some frames stayed for two, others were
never seen. They now wait for the refreshes the page counts, as DXGI's `Present` did already.

An empty Direct3D 9 program in headless Chrome on an RTX card, a minute at 60 refreshes a second, 3,600 of them:

| | before | now |
|---|---|---|
| Refreshes with one new frame | 2,111 | 3,600 |
| with none | 745 | 0 |
| with two, the first never seen | 744 | 0 |

With 2 to 12 ms of work in each frame it was 2,267, 737 and 596, and is 3,600, 0 and 0.

Many of these games move a step a frame, so they go by the refreshes only while those are about 60 a second (at 120 Hz every
second one counts). On another display they keep the clock: at 173 Hz the same program's frames came as before.

The cost: where the page counts 57 to 59 a second (a display of 65 Hz, or one of 60 that misses some), such a game runs 1 to
5 % slower than by the clock. The rate is measured over 2 s, so at the start, and after a change, it can run at the wrong
speed for about that long.

A game that waits for the vertical blank and then flips had a frame every second blank. It has one every blank now.
A .NET game's frame is sent before the wait, not after it.
