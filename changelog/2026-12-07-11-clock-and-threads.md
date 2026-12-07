---
title: The virtual clock with threads
---
On the virtual clock (`SW_CLOCK`), a sleep used to move the app's time at once, whichever thread slept. ezEngine's
Asteroids has a thread (Tracy's) that calls `Sleep(10)` in a loop: during its session the sleeps moved the clock
34,270 s, and the session played in 6 frames where Wine shows about 60 a second. Now the thread that presents frames
is the frame thread. After the first frame only its sleeps move the clock; another thread's sleep waits until the
clock gets there, and waits with a time-out end on the clock's time. When every thread waits, the clock moves to the
earliest time one of them wakes at, so a frame thread that waits for a sleeping thread goes on.
`fixtures/clockthreads` has a sleeping thread, a thread that sleeps and signals, and a spinning one: the times it
prints are its frames times 16.667 ms plus what its main thread waited, the same on every run
(`tests/run.sh clockthreads`). Before, its first wait printed 46,386,613 ms on one run and 47,564,193 ms on the next.
Apps with a thread that sleeps after their first frame now get other frame numbers on the virtual clock.
