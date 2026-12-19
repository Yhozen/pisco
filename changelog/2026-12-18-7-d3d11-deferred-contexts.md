---
title: "Direct3D 11's deferred contexts"
---
A Direct3D 11 program can now record its draws on deferred contexts, on any thread, and execute the command lists
on the immediate context. Before, `CreateDeferredContext` answered `E_NOTIMPL`.

- **Recording.** Each call is written down with its arguments and copies of what they point at, and holds the
  objects it names until the list is released. `Map` with `DISCARD`, and `NO_OVERWRITE` after it, give the list
  memory of its own. The deferred context's `Get` methods answer its own state.
- **Executing.** `ExecuteCommandList` makes the calls again on the immediate context, as Direct3D 11's runtime
  does for a driver without command lists. The state is cleared before and after, or kept when asked.
- **Checked on a program of our own**: a second thread records 3,072 squares a frame, one list a frame, while the
  immediate context executes the frame before. In Chrome the frame read back is the same as when it is drawn on the
  immediate context, for a 32-bit and a 64-bit build.
