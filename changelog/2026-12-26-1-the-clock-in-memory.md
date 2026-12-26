---
title: A clock read is a load from memory
---
An engine reads its clock many times a frame: Gothic 1 Remake's render thread spent 4.6 of 24 seconds in
`QueryPerformanceCounter` in one trace of the page on an M1, and its task threads wait in loops of `rdtsc`. Each read was
a call out of WebAssembly into JavaScript, some 90 ns in Node.

Now a thread that reads the clock 4,096 times within 20 ms has the host start a ticker: a thread of its own that writes the
host's clock, in microseconds, to a word of the app's memory every 0.1 ms or so. `QueryPerformanceCounter`, `rdtsc`,
`GetTickCount` and the runtime's own clock read that word. The clock still only goes forward, on each thread and across
threads, and a reader that finds the word standing (a ticker held up) asks the host again. The virtual clock and a held
clock (`longest_frame`) are as they were.

In Node on our x86 machine a read went from 90 to 15 ns, an `rdtsc` from 80 to 9. The ticker costs some 6 % of a
processor core while it runs. `tests/run.sh clockreads` reads the clock as an engine does and fails above 30 ns a read.
