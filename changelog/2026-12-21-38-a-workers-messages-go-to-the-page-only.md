---
title: "In the browser, what a thread says goes to the page only"
---
The workers of an app's threads spoke to the page on a channel that each of them listened to as well. A worker that
waits, or runs the app's code, never took the others' messages, and they stayed in memory for as long as it lived. A
program of our own that prints 20,000 lines left the tab at 2.6 GB; it is at 0.3 GB now. Each worker now speaks to the
page on its own port. An app that says little gained little: a stored file's bytes were never held more than once.
