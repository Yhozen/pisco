---
title: A clock read is a load from memory
---
An engine reads its clock many times a frame: Gothic 1 Remake's render thread spent 4.6 of 24 seconds in
`QueryPerformanceCounter` in one trace of the page on an M1, and its task threads wait in loops of `rdtsc`. Each read was
a call out of WebAssembly into JavaScript, some 90 ns in Node.

Now a thread that reads the clock 4,096 times within 20 ms has the host start a ticker: a thread of its own that writes the
host's clock, in microseconds, to a word of the app's memory every 0.1 ms or so. `QueryPerformanceCounter`, `rdtsc`,
`GetTickCount` and the runtime's own clock read that word. The clock still only goes forward, on each thread and across
threads. A reader that finds the word unchanged after 64 reads asks the host and moves it on, so a wait of a few cycles
of `rdtsc` (Unreal's: 53) ends as it does on the host's clock, and not at the next tick. The virtual clock and a held
clock (`longest_frame`) are as they were.

In headless Chrome on an M1 a read went from 260 to 280 ns to 21; in Node on our x86 machine from 87 to 46, where the
fence before each read is an `mfence`. Gothic's frames at the low preset took 35.3 ms against 35.5 with the host's clock,
in one run: no faster there yet. The ticker costs some 6 % of a processor core while it runs. It rests when few of its
ticks are read, and wakes when a thread reads that often again. On Windows a thread that waits 0.1 ms is woken after
15.6, so there the ticker ends at once and the clock is read from the host as before: with it, two reads around 3 ms of
work were the same four times of five. `tests/run.sh clockreads`
reads the clock as an engine does, and fails above 60 ns a read or above 20 us for a wait of 53 cycles.
