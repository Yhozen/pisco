---
title: Less work for waits on no handle and for small memory regions
---

Three changes made for Gothic 1 Remake cost other apps something. That is taken back.

A wait on no handle fails at once, and some programs do it in a loop: Rise of the Tomb Raider polls so. Such a wait took the
lock that every signal and every other wait needs. Now it fails before the lock, with the same errors, and so do SetEvent,
ResetEvent, PulseEvent, ReleaseSemaphore and ReleaseMutex. In Node on an M1, an event set and waited for took 184 to 390 ns
while another thread polled like that, and 408 to 986 while two did. Now it takes 40 to 72, as with no thread that polls.
No game was measured.

A small memory region that takes the place of a released one is checked for old bytes only in the pages it asks for, not in
64 KiB. A region of 4 KiB taken, written once and released takes 0.4 to 0.6 us instead of 2.6 to 4.1.

A Linux app's small mappings come from the 64 MiB its process starts with again, and no longer make its memory larger while
there is room. A fork copies all of that memory, and the page uses an ended process's memory again only for one of just the
same size. A test program with 60,000 small blocks forked at up to 73.25 MiB, and now at 72. neofetch itself was not measured.

Tests: `tests/run.sh waits` (more calls on no handle), `memgrow` (small regions and larger ones over the same places, each
zero to its last byte) and `linux` (a fork with 40,000 blocks allocated; the largest memory is 72 MiB). `waits speed` and
`memgrow speed` print the times.
