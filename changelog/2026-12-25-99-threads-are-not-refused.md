---
title: A page no longer refuses an app its threads
---

The page keeps 32 workers ready for an app's threads. An app that started more than that at once was refused some of them:
`CreateThread` returned 0, which Windows does not do for that. An app that did not ask again went without the thread, and a
game whose loader was refused waited for it for ever. It never happened in Node.

Now the start waits for the next worker, some 20 ms. If none comes for 10 s, the page has no more to give: that start is
refused, and the next ones at once.

`tests/run.sh threadsend` starts 64 threads at once, then 64 while the starter holds a lock they take, and fails if one is
refused. Before the change, 63 of the second 64 were.
