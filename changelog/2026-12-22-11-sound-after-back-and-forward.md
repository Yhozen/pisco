---
title: "Sound is whole after the browser's Back, then Forward"
---
Chrome keeps a page for some minutes when you leave it. With Back and then Forward the app is still running, where you
left it. But its sound crackled from then on: Chrome 159 runs the page's sound at half its speed after the return, and half
of the app's sound was left out, in pieces of 0.12 s. Loading the page again helped, and lost the app's state.
A tab that Chrome stops in the background and wakes later has the same fault.

The page now opens its sound anew when Chrome wakes it, on the same ring, and the sound goes on whole.
`tests/run.sh soundreturn` does both in headless Chrome.
