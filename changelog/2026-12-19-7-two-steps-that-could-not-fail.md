---
title: "Two test steps that could not fail, and the fault they hid"
---
`tests/run.sh d3d11pools` and `d3d11cbs` printed FAIL and ended with exit code 0, so the run said ok whatever they
found. They end with their verdict now, as the other Direct3D 11 steps do.

- **What it hid.** `SW_GPU_VERIFY=1` says a buffer write the runtime was not told of. It noted such a write by its
  4 KiB page for 6 frames before it said it, and any reported write in that page took the note back. Since small
  buffers share slabs, in slots of 256 bytes, a neighbour written each frame could keep it unsaid for ever. Whether
  one was depended on which slots came free, so the check failed in some CI runs and never on a Mac.
- **It notes by the block of 256 bytes now**, as writes are reported. `tests/sent.mjs` has the case, with no timing in
  it: a write with no report beside 15 slots written every frame.
- **`pagebuild` runs its builder again, once, when Node itself stops** with V8's "Check failed: jit_page", a known
  defect of Node 24 (nodejs/node#67556) that ended three of our CI runs in a day. Any other failure fails the step.
