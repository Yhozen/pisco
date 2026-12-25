---
title: What another thread may free is not touched any more
---

Four places in PISCO still used something that another thread could already have let go. A file read told the program that
it had ended before it wrote how many bytes there were, and looked at the program's record once more after that. An event,
a semaphore or a mutex could be closed by one thread while another was signalling it or waiting for it. And in the browser
a new thread could read its start values after the next one's were written over them.

All four were found by reading the code, not by a program that failed. Signals and waits take as long as before: an event
set and waited for is 38 to 42 ns in Node on an M1, before and after.
