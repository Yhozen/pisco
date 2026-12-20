---
title: "A signal ends the waits itself: a SetEvent with a ResetEvent right after it is no longer lost"
---
On Windows `SetEvent` releases a thread that waits before it returns. Ours set a flag and woke the threads, which
looked at the flag when they ran again: a `ResetEvent` right after had cleared it, and the thread waited on. BioShock
Remastered signals its file reader so, once a frame, and in no other way. Now whoever signals takes the event, the
semaphore or the mutex for each wait that can end, and wakes those threads and no others.

- `fixtures/waits`, a program of our own at 32 and 64 bits: a thread that waits goes on at `SetEvent` and `ResetEvent`
  in 10 of 10 rounds; before, in none. `PulseEvent`, which was missing, is there.
- BioShock Remastered's first level in Chrome, the same 235 s before and after: the file reader waited 84.6 s in all
  for 17 signals, now 0.9 s for 111. Its larger textures wait for that thread: they came about one in 6 s, now about
  one a second.
- A save by hand in its pause menu: the picture stood for 68 s, and the save was written when a signal got through by
  chance. Now it is written about 5 s after the key, and loads in a new run.
- With 40 other threads waiting, a signal to a thread and its answer take 5.5 µs instead of 85; with none, 3.9
  instead of 4.0.
