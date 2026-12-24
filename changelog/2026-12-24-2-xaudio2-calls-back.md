---
title: Games whose sound library waits for XAudio2 are heard
---
XAudio2 works in passes of 10 ms and calls the program at the start and the end of each. The runtime took such a
callback and never called it. A sound library whose output thread waits for that call mixed nothing, and the game was
silent. The engine's callbacks are now called at every pass, a voice is told how many bytes it lacks even when it has no
buffer yet, and stopping the engine stops the passes.
