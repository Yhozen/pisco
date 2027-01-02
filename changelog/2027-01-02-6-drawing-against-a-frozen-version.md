---
title: The page's drawing is tested against an older version of itself
---
For developers: `tests/run.sh drawcost` fails when the page does more for the same recorded frames than a frozen older version: a lost draw, more calls, more bytes, or 1.3 times the time (with some room for what is a matter of time). And
`tools/perf/page-ab.mjs` measures a game of your own in Chrome with two versions in turn.
