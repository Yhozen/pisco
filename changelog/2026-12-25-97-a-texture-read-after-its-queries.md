---
title: A texture read back has the answers of the queries before it
---

A Direct3D 11 program that maps a texture to read it waits until the GPU has done the copy. The GPU has then run all the
work before the copy too, so the answers of the queries that ended there are ready. Here they sometimes were not. The Map
looked only at how far the page had read the program's commands, and the counts come a little later. When the program's
thread was held up for a moment, as on a machine with other work, the page had already read past the copy, and the Map
returned before the counts were there.

A Map that reads a texture now returns, or with `D3D11_MAP_FLAG_DO_NOT_WAIT` succeeds, once those answers are written as
well. It waits for nothing later than its own copy; before, it waited for everything sent so far.

`tests/run.sh d3d11queries` failed now and then because of this. With 12 runs at once on four cores, 39 of 200 failed
before and none of 200 after. The test has a new line that does not need a busy machine: on the runtime before it finds 0
of 8 answers in every run, now 8 of 8.
