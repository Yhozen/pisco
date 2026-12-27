---
title: A game that asks for an answer in a loop sleeps between the asks
---

A Direct3D 11 game can ask the graphics card how many pixels of its draws were seen. Gothic 1 Remake asks in a loop until the
answers are there, and that loop took processor time for nothing. Now a thread that has asked 32 times within 100 us sleeps
until the page has written more, 1 ms at most, and then asks on. A program that asks once a frame, or does more than about
3 us of work between two asks, is not put to sleep. One that holds a lock around each ask keeps other threads from it for longer
than before; no game is known to do that. Both are measured in [docs/ezengine.md](docs/ezengine.md#short-work-between-two-asks).

Measured with Gothic 1 Remake: Nyras Prologue, 1280x720, medium settings, standing at one place of one save, on an M1. In one
run the runtime switched between the two ways every 200 frames; the numbers are medians of seven laps and more:

| | a frame | the page and the game together | Chrome's GPU process |
|---|---|---|---|
| asks without a pause | 49.9 ms (49.4 to 51.1) | 332 % of a processor core | 64 % |
| sleeps between the asks | 50.5 ms (50.3 to 51.4) | 283 % | 61 % |

It was a trial build with other changes too, to the page as well; the game was not measured with this change alone. About
22 ms of each frame are slept. The frame rate is the same within the spread of the laps: the graphics card is the limit there.
The Mac did other work in the background during the run, which fell on both ways alike. No other game was measured.

`tests/gfx/d3d11-queries.sh` counts the asks of a program of ours that waits so: 20,000 at most for an answer, and more without
the change. It also checks that 900 asks made once each, and loops with 10 us of work between two asks, never sleep.
`SW_D3D11_STATS=1` prints the asks and the sleeps of any game.
