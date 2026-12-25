---
title: A buffer written many times a frame no longer makes the game wait
---

Gothic 1 Remake, an Unreal Engine 5 game, keeps some of what it draws with in one small buffer and writes that buffer again
and again within a frame.
PISCO had two places for such a buffer. Every second write waited until the page had read what was there, and the frame
was sent in pieces for it. Now the buffer gets twice as many places each time all of them are in use, up to 2 MiB.

In Gothic 1 Remake: Nyras Prologue, at one place of one save on an M1, the game waited 10.4 times a frame, 8 to 11 ms in
all, and waits 0.4 times. A frame is sent in 1.7 pieces instead of 11.7. The buffers take 473 MiB instead of 463. The
frame rate is the same, 19.7 to 19.8: the graphics card is the limit there.

`tests/gfx/d3d11-cbs.sh` counts the waits of a program that writes such buffers: 64 in four frames, where it was 279.
