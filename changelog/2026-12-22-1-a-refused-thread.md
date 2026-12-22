---
title: "A thread the page refuses leaves nothing behind"
---
The page keeps 32 workers ready for an app's threads. An app that starts more at once is refused some for a moment, and each
refusal kept 1 MiB for good. A program that asks again until it has its threads could fill its memory that way. All of it goes back now.
