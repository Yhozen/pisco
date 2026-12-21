---
title: "Direct3D 11 compute shaders with a group sync inside control flow"
---
WebGPU's language takes a barrier only where it can see that the whole thread group comes to it. The translator keeps
a shader's registers where it cannot see that, so Chrome refused a compute shader with a group sync in an `if` or a
loop: 9 of the 196 in Rise of the Tomb Raider's exe, light culling among them, whose dispatches were then left out.

- **The conditions around a sync** are now the group's first thread's, read back by all (`workgroupUniformLoad`): those
  of the constructs around it, and of each `break`, `continue` and `ret` that could go past it. Chrome now makes a
  pipeline of all 190 of the exe's compute shaders that translate.
- **Nothing else changes**: 132,909 other shaders (BioShock Remastered's, ezEngine's and Rise's) give the same bytes.
- **The check against a reference interpreter** runs compute shaders too now: shared memory, atomics, buffers, storage
  textures and multisampled textures. The words that depend on the order threads come in cannot be compared.
- **The check compares integers as bits.** It took any two small integers for equal, as both are denormals when read as
  floats. With the exact comparison no result of our own shaders changed.
