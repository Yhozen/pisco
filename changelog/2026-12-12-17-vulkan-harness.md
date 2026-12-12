---
title: The Vulkan test passes only when it checked something
---
`tests/gfx/vulkan.sh` (`tests/run.sh vulkan`) said PASS in cases where it had checked nothing, or where a step had
failed without the comparison seeing it. Now:

- An unknown part in `VULKAN_PARTS` is an error, and a run in which no part ran fails.
- The oracle: the native programs are built again each run (with `NATIVE=0`, or with no Vulkan loader, the oracle
  is skipped rather than run from an old build); each program's exit code counts; `VK_DRIVER_FILES` is set with
  `VK_ICD_FILENAMES`, and a second driver that reports the first one's device fails; old pictures are removed first,
  and a missing picture fails.
- Chrome: old translations are removed before `tools/shader-prep.mjs`, and its failure fails the program; a non-zero
  exit of `tools/run-chrome.mjs` fails; a shot passes on the largest difference of any pixel (at most 2), not on a
  rounded share of differing pixels.

Checked: 16 of 16 on main as it is (oracle on MoltenVK and SwiftShader, Node, Chrome); `VULKAN_PARTS=bogus` and
`NATIVE=0 VULKAN_PARTS=oracle` now fail; a native program changed to exit 3 fails the oracle part.
