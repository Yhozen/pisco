---
title: Four tests do not read an earlier run's lines
---

`tests/steam.sh`, `tests/bigapp.sh`, `tests/steer.sh` and `tests/registry-kept.sh` start a program and wait for a line
in the file it prints to, such as a server's address. That file could still hold the line of an earlier run or round,
whose program is gone by then. They empty it first now. Nothing of `pisco` changes.
