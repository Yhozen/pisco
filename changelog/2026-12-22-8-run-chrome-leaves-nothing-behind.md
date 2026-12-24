---
title: "run-chrome leaves no Chrome and no profile behind"
---
`tools/run-chrome.mjs` runs an app in headless Chrome for the tests. When its output was closed (`| head`) or its terminal
was, it ended and its Chrome went on: idle, but with some 500 MB of memory. And nearly every run left its temporary
profile, a few small files, because it deleted the folder while Chrome was still writing.

It now ends Chrome in these cases too, and deletes the profile once Chrome has ended. It ends its own Chrome only.
On Linux the folders that Chrome makes in the temporary folder for itself go with the profile.
`tests/run.sh chromeends` checks both.
