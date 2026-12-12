---
title: The speed gate's limit on GitHub's runners is 5 %, from their measured noise
---
`tools/perf/ab.sh` failed a workload in CI only when it was 10 % slower (or twice its noise), a number set before the
runners' noise was known. 22 runs of the speed jobs (66 workload results, most from pull requests that did not
change the games' code) moved Narbacular Drop's level by at most +4.1 % and Tag's level 2 by at most 2.3 %;
Narbacular Drop's tutorial, a window of 0.1 ms a frame, by +5.3 %. The floor in CI is now 5 %, and 10 % for the
tutorial. A new variable, `PERF_LIMITS`, gives a workload a floor of its own (`nd:tutorial=10`).

- **Checked**: with these floors none of the 66 would have failed (at 3 % for all, 4 would have). A test on made-up
  times: +4.5 % passes at 5 %; +8 % on the tutorial passes at 10 % and fails without `PERF_LIMITS`.
