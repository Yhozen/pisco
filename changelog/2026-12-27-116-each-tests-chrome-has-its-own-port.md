---
title: Each test's Chrome has a port of its own
---

`tools/run-chrome.mjs` looked for a free pair of ports, one for the page's server and one for Chrome's DevTools, before
anything held them. Two runs that started together could take the same pair. Then both talked to one Chrome, and one of
them printed the other's page: a test failed for it once in CI (`steam`, three runs at once), and could also have passed
on another run's page. Now the system gives each its port. The server tells it, and Chrome writes it into its profile.

`PORT` is the page's server's alone. When another program has it, the run says so and ends with status 1; it used to
show that program's page. Chrome's DevTools port is no longer `PORT` plus 1000: `STEER=1` prints it.
