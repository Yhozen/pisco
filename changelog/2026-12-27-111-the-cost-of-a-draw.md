---
title: What the page's GPU back end costs a draw, measured without a GPU
---
`tests/run.sh drawcost` draws GPU captures of three programs of our own again with the page's back end
(`web/gpu/backend.js`), in Node, over a WebGPU device that only counts and notes what it is asked. No browser and no GPU
are needed, so a change to the back end's speed can be measured on any machine, and one that should change none of its
calls can be checked by drawing one capture before it and after it: the device keeps a hash of every call, in order,
with its arguments. Of data that is written it notes the kind and the length, not the bytes. (Two captures of a program
differ, so two runs of the step do not have the same hash.)

The programs are `record64`, a frame with a game's counts (2,353 draws in 830 passes), `pools32` and `many64`. Each
capture is drawn twice, and the two must ask the device the same. Then the back end's time a frame and a draw is
printed; it is not checked, as a machine's load moves it. On our cloud machine `record64` takes about 9 us a draw.
