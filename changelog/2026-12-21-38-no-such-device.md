---
title: "Windows programs are told there is no codec, mixer or microphone"
---
64-bit programs get an error from the audio codec manager (`msacm32`), as 32-bit ones did, and either gets one from the
mixer's wide functions and `waveInMessage`. Without an answer they returned 0, which there means success. 64-bit programs
can ask `OpenFile` whether a file exists. A failed assertion of the program's own (`_wassert`) ends it with its text.
