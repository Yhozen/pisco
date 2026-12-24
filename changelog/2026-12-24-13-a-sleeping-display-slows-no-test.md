---
title: A sleeping display no longer slows a run in headless Chrome
---
When the Mac's display went to sleep, Chrome called the test page hidden and gave its process a background priority: a game
that ran at 38 frames a second ran at 8, and no log said why. `tools/run-chrome.mjs` now starts Chrome so that its page
stays in the foreground.
