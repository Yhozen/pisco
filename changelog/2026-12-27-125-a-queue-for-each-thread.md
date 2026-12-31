---
title: In a 32-bit app each thread has its own messages
---
A 32-bit app had one message queue for all its threads. A second thread that waited in `GetMessage` could take what was
meant for the first: a key, a timer, or the `WM_QUIT` the first one waits for. On a runner 5 of 958 runs of
`fixtures/win64api`, built for 32 bits, stopped for good that way. Now a thread gets its own windows' messages, what is
posted to it, its timers and its `WM_QUIT`, as on Windows and as a 64-bit app already did. `PostThreadMessage` reaches
every thread that has a queue, not the first alone.
