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

A Map that only writes such a texture now waits in the same way for a read of it that is still due. It did not wait at
all, and the texels of the copy could land on what the program had just written: in Chrome, in 4 of 4 tries of the test.

`tests/run.sh d3d11queries` failed now and then because of the first fault. With 12 runs at once on four cores, 39 of 200
failed before and none of 200 after. The test has two new lines that do not need a busy machine. In Node the runtime
before finds 0 of 8 and 0 of 4 answers, now 8 of 8 and 4 of 4.
