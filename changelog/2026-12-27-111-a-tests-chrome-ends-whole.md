---
title: A test's Chrome ends with all its processes
---

`tools/run-chrome.mjs` starts Chrome as a process group of its own and ends the whole group. Before, a helper process that
was still starting could make the temporary profile's folder again after it was removed, and the test `chromeends` failed:
26 of 40 runs under load, none of 40 now. When Chrome itself dies, the run ends at once and says so. It used to wait for
its time limit.
