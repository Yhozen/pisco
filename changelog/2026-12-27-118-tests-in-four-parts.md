---
title: The tests of a pull request run in four parts, side by side
---
Every pull request waited for one job of 52 to 88 minutes. Its steps now run in four parts, each on a runner of its own.
Every step still runs once, in the order it had, one after another within its part. Three of the parts first make the
test programs that the step `build` makes in the other.

`tests/run.sh part <n>` runs one part, and `tests/run.sh parts` lists them. With no step named it runs all of them, as
before. The parts are the list of default steps cut at three places, so a new step falls into one by itself, and the
step `steps` checks that nothing is left out. The job `tests` is still the one to look for: it is green when all four are.
