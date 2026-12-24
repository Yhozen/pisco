---
title: "In the browser, a thread's worker ends with the thread"
---
Each of an app's threads runs in a worker of the page. When a thread ended, its worker stayed, with its own instance of
the app's code. An app that starts a thread every few seconds, as Rise of the Tomb Raider does, held one more each time.
The page now ends the worker once it has read what the thread sent last: its lines, and the files it stored.
A program of our own that starts and ends 320 threads left 353 workers; it leaves 33 now, the pool that waits for
threads and the app's main thread.
