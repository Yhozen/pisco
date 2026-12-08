---
title: A session's step after a long frame
---
A session step that was due more than a second of the app's time before the frame that reaches it now begins at
that frame. ezEngine's Asteroids loads its world between its first and second frames while its clock moves on,
and the whole of its session used to play inside that gap: each key went down and up before the game looked.
Now its keys reach the game, and Escape ends it. Sessions whose frames come regularly play as before.
