---
title: FMOD Ex's own DLL plays through the runtime's sound
---
BioShock Remastered keeps its sound in 65 FSB5 banks (36 hours, 10,882 sounds), all Vorbis with the codec's setup
headers left out: only FMOD Ex's own `fmodex.dll` can decode them. That DLL is now lifted with the game and plays
through the devices of `base/windows-x86`:

- **winmm's wave output**: one device on the runtime's mixer, PCM and float of 1 to 8 channels, headers queued and
  played in order, callbacks as a function (from a thread of the device's), an event, a window's or a thread's
  messages, loops, pause, reset and the position. FMOD's WinMM output plays one looped header and reads the position.
- **DirectSound 8**: `DirectSoundCreate8`, the `IDirectSound8` and `IDirectSoundBuffer8` interfaces, wider formats,
  position notifications that a virtual clock waits for, dsound.dll's ordinals, and CoCreateInstance of its class.
- **msacm32** answers as a system without codecs, and there is no capture device.
- `fixtures/winaudio` checks all of it in Node (`tests/run.sh winaudio`). `fixtures/fmodex`, a program of ours with
  the user's DLL, plays tones, a bank's music and a reverb (`tests/run.sh fmodex`): through DirectSound and WinMM the
  recording holds the same samples as FMOD's own WAV writer output.
