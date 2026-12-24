---
title: A Linux app that starts many processes no longer runs out of memory
---
Since 22 December the runtime kept 512 MiB of untouched memory ready for every app. A Linux app's `fork` copies all of a process's
memory, so each new process paid for it: neofetch, with 82 forks, took 14.9 GB and was stopped. A Linux process has one thread
and does not need memory ahead, so it keeps none now.
