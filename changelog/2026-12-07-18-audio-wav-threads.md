---
title: A test for a recording made by several threads
---
`SW_AUDIO_WAV` in Node lost the sound when the mixer ran on more than one thread: each thread kept its own place in
the file. That was fixed without a test. `fixtures/wasapi --threads` now plays each of its two tones on a thread of
its own, with the main thread waiting, and `tests/run.sh wasapi` records it twice on the virtual clock: three threads
mix, and the recording must be 2.0 s, each second at -15 dB, the same samples as the run without threads. With the
old `audio_dump` the file said it held 0.02 s and the check failed; with the fix it passes.
