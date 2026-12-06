---
title: WASAPI on the mixer
---
64-bit Windows apps can play sound through Windows Core Audio (WASAPI) in shared mode. ezEngine's samples need it:
FMOD Studio and miniaudio, their two sound plugins, both play through WASAPI. A test program of our own plays two
tones, one polled and one event-driven. In Node, strict, it prints what it prints under Wine, and its sound is the
same samples on every run.

- one render endpoint, the audio client and its render client, clock and volumes, on the runtime's mixer
- PCM or float at any rate (`AUTOCONVERTPCM`), up to 8 channels
- on the virtual clock, a wait on the stream's event moves the clock to the next period, as `Sleep` does
- `tests/run.sh wasapi`, a default step
