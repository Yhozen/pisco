---
title: One clock for every thread in the page, and a cheaper one
---
In Chrome on Windows one thread of an app could read a time before one that another thread had already read. Each worker's
clock is rounded by the browser on its own, in steps of 5 us, so two threads' clocks could stand one step apart. Four
threads that read the clock and tell each other did so in 1.9 to 2.2 million of 4 million reads. The threads now share
the latest time told, and none is told an earlier one: 0 of 4 million, three times. In Node the threads agreed already.
A thread whose clock is more than 1 ms off the others' (a browser may give one, when the date was set) shares with those
that agree with it: it holds nobody up, and nobody holds it.

A read also costs less. The hosts asked for `performance.timeOrigin` at each one; they ask once for each thread now. In
Chrome 159 it was the same after 20 s, and after a tab was frozen for 10 s. The clock's cost a read, in Chrome on Windows
with a Core Ultra 9 290HX (24 cores), all threads reading in a loop, the median of three:

| Threads | before | now |
|---|---|---|
| 1 | 231 ns | 63 ns |
| 4 | 221 ns | 63 ns |
| 12 | 229 ns | 73 ns |
| 24 | 287 ns | 107 ns |

In Node on Windows a `QueryPerformanceCounter` went from 88 to 65 ns.

`tests/run.sh clockthreads` reads the page's clock from four threads whose clocks are 5 us apart, also beside one 2 s
ahead and one 2 s behind.
