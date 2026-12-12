---
title: The speed gate shows how a game's trace differs
---
When a run of Narbacular Drop or Tag does not reach its checkpoints as recorded, `tools/perf/ab.sh` now prints the
difference from the recorded trace (and the first lines the run printed besides its checkpoints) in its own output,
so the CI log says what changed without downloading the job's files.
