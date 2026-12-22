---
title: Android, a stream's picture in the page (work in progress)
---
In headless Chrome, the app's menu reached with Back and a live H.264 stream chosen with taps: its picture decoded by
WebCodecs and drawn under the app's windows, about 33 new frames a second with none dropped, and its sound
([docs/android.md](https://github.com/Yhozen/pisco/blob/7f4474159e06/docs/android.md)). HEVC streams need a browser whose
WebCodecs decodes HEVC (Chrome on macOS and Windows; not checked yet).

- `PRESS=<s>:<key>` in tools/run-chrome.mjs: a key at a time by its name (Escape is an Android app's Back).
