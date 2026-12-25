---
title: Super Meat Boy, from your own copy, through its first level
---

A recipe for Super Meat Boy (2010, the 32-bit Windows version), which builds from the folder Steam installed and two cabinets
of Microsoft's DirectX redistributable. Scripted keys take it from the start through its scenes and menus, play level 1-1 to
its end and go on to 1-2, with nothing left unanswered. Its save is there at the next start. It was not played by hand yet,
nor on a real GPU, and nothing is compared with Wine.

What the runtime for 32-bit Windows gained:

- **Direct3D 9's shader model 3**, vertex and pixel, its rules drawn and read back in `tests/run.sh d3d9pixels`
- **XAudio2 2.7**, with Microsoft's ADPCM, submix voices and callbacks (`tests/run.sh xaudio27`)
- a sampler with no texture reads black; its draws were left out before
- `EnumDisplaySettings` lists the modes that fit the recipe's `display`, not always up to 1600x1200
- DirectInput lists the mouse and the keyboard; registered waits, timer queues, event tracing and `xinput9_1_0.dll`

And on a virtual clock (`SW_CLOCK`), a program whose other threads all wait for ever no longer sees its clock jump by days
while one of them computes.

[docs/super-meat-boy.md](https://github.com/Yhozen/pisco/blob/main/docs/super-meat-boy.md) has what was measured.
