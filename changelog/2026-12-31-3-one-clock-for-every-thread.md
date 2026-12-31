---
title: One clock for every thread in the page, and a cheaper one
---
In Chrome on Windows one thread of an app could read a time before one that another thread had already read. Each worker's
clock is rounded by the browser on its own, in steps of 5 us, so two threads' clocks could stand one step apart. Four
threads that read the clock and tell each other did so in 1.9 to 2.2 million of 4 million reads. The threads now share the latest time told, and
none is told an earlier one: 0 of 4 million, three times. In Node the threads agreed already.

A read also costs less. The hosts asked for `performance.timeOrigin` at each one, which never changes in a page's or a
worker's life. They ask once for each thread now. A `QueryPerformanceCounter` in a loop, on Windows with a Core Ultra 9
290HX, three runs each:

| | before | now |
|---|---|---|
| Chrome | 268 to 350 ns | 95 to 116 ns |
| Node | 87 to 88 ns | 65 to 66 ns |

`tests/run.sh clockthreads` reads the page's clock from four threads whose clocks are up to 5 us apart.
