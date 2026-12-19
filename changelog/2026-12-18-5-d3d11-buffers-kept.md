---
title: "Direct3D 11's buffers stay on the GPU"
---
A Direct3D 11 game's buffers are now sent to the GPU once, and then only where the game wrote them. Before, each
part of a frame sent again every buffer it read, a vertex buffer from its offset to its end.

- **The front end reports each write.** `Unmap` and `UpdateSubresource` say which bytes of a buffer changed
  (`GPU_RESOURCE_REPORTED`), and the back end keeps the rest. On a program of our own that draws 3,072 times a frame
  from a pool of 5.5 MiB (`fixtures/d3d11-many/pools.c`), a frame sends 1.4 MiB in 14 writes, where it sent 21 MiB in
  6,155. The page's thread works 11.9 ms a frame instead of 15.5 on an Apple M1's GPU (58 frames a second for 49),
  10.7 instead of 14.5 on a software one. The frame read back is the same (its checksum and 10 cells).
- **Both back ends count what they send**, by kind and frame: a `gpu sent:` line at the end of a run, in the page and
  in Node, so a test can hold a number without a GPU.
- **`SW_GPU_VERIFY=1` checks the reports**: what the back end keeps is compared with the game's memory at each use,
  and a write nobody reported is said, with the buffer, the byte and the call that should have reported it.
- **`Map` with `D3D11_MAP_FLAG_DO_NOT_WAIT`** on a staging texture answers `DXGI_ERROR_WAS_STILL_DRAWING` until the
  GPU's bytes are there, instead of waiting for them.
