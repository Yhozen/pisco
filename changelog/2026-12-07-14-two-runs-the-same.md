---
title: Two runs of Asteroids, the same
video: ez-asteroids-video-2026-12-08
---
ezEngine's Asteroids, played from its session on the virtual clock in Chrome, twice: the first screenshot at frame
901 and the second at frame 1135 on both runs, and no pixel of difference between the runs' pictures. Before, the
first shot fell on frame 661 on one run and 660 on the next, and 76 % of the pixels differed by a level or two.
Four things moved the app's clock by other amounts on each run, found by counting them in a trial build. A thread
that sleeps in a loop still moved it before the first frame. The engine's profiler reads the clock about 450 times a
frame, and 64 reads in a row moved it. A worker that read the clock was taken for an idle thread, so the clock
jumped while the main thread waited for it. And a thread that found a critical section taken was counted as blocked
after its owner had left. Testing Chambers needed two more (its main thread spins on `Sleep(0)` for FMOD's threads,
and asks a Direct3D 11 query 6.4 million times while the page compiles shaders). It now reaches its two
checkpoints at the same frames on two runs, 3597 and 3846, with under 1 % of its pictures' pixels more than 2 levels
apart. `tests/run.sh clockthreads` has the new cases.

The video: Asteroids' session in Chrome on an M1's GPU, on the host's clock (the build of 2026-12-08).
