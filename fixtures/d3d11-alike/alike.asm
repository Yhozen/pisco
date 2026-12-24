// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-alike/alike.asm: alike.c's shaders, in the assembly of tools/dxbc-wgsl/dxbc-asm.mjs. The three vertex
// shaders work out one position in the same order, a vertex moved by two bones and then seen by a camera: b0 is the
// camera's four rows, b1 the bones, three rows each. They differ in how they say it, as a compiler's output does.

// mad for every sum
vs_4_0
in  v0.xyz  PLACE 0
in  v1.xy   BONE 0 uint
in  v2.xy   WEIGHT 0
out o0.xyzw SV_Position 0
dcl_constantbuffer cb0[4], immediateIndexed
dcl_constantbuffer cb1[24], dynamicIndexed
dcl_input v0.xyz
dcl_input v1.xy
dcl_input v2.xy
dcl_output_siv o0.xyzw, position
dcl_temps 5
imul null, r0.xy, v1.xyxx, l(3, 3, 0, 0)
mul r1.xyzw, v2.yyyy, cb1[r0.y + 0].xyzw
mad r1.xyzw, cb1[r0.x + 0].xyzw, v2.xxxx, r1.xyzw
mul r2.xyzw, v2.yyyy, cb1[r0.y + 1].xyzw
mad r2.xyzw, cb1[r0.x + 1].xyzw, v2.xxxx, r2.xyzw
mul r3.xyzw, v2.yyyy, cb1[r0.y + 2].xyzw
mad r3.xyzw, cb1[r0.x + 2].xyzw, v2.xxxx, r3.xyzw
mov r4.xyz, v0.xyzx
mov r4.w, l(1.0)
dp4 r0.x, r1.xyzw, r4.xyzw
dp4 r0.y, r2.xyzw, r4.xyzw
dp4 r0.z, r3.xyzw, r4.xyzw
mul r1.xyzw, r0.yyyy, cb0[1].xyzw
mad r1.xyzw, r0.xxxx, cb0[0].xyzw, r1.xyzw
mad r1.xyzw, r0.zzzz, cb0[2].xyzw, r1.xyzw
add o0.xyzw, r1.xyzw, cb0[3].xyzw
ret

// the bones' fourth column by mul and add, the rest as above (and an output that is not the position)
vs_4_0
in  v0.xyz  PLACE 0
in  v1.xy   BONE 0 uint
in  v2.xy   WEIGHT 0
out o0.xyzw SV_Position 0
out o1.xyzw TEXCOORD 0
dcl_constantbuffer cb0[4], immediateIndexed
dcl_constantbuffer cb1[24], dynamicIndexed
dcl_input v0.xyz
dcl_input v1.xy
dcl_input v2.xy
dcl_output_siv o0.xyzw, position
dcl_output o1.xyzw
dcl_temps 6
imul null, r0.xy, v1.xyxx, l(3, 3, 0, 0)
mul r5.x, v2.x, cb1[r0.x + 0].w
mul r5.y, v2.x, cb1[r0.x + 1].w
mul r5.z, v2.x, cb1[r0.x + 2].w
mul r4.x, v2.y, cb1[r0.y + 0].w
mul r4.y, v2.y, cb1[r0.y + 1].w
mul r4.z, v2.y, cb1[r0.y + 2].w
add r5.xyz, r5.xyzx, r4.xyzx
mul r1.xyz, v2.yyyy, cb1[r0.y + 0].xyzx
mad r1.xyz, cb1[r0.x + 0].xyzx, v2.xxxx, r1.xyzx
mul r2.xyz, v2.yyyy, cb1[r0.y + 1].xyzx
mad r2.xyz, cb1[r0.x + 1].xyzx, v2.xxxx, r2.xyzx
mul r3.xyz, v2.yyyy, cb1[r0.y + 2].xyzx
mad r3.xyz, cb1[r0.x + 2].xyzx, v2.xxxx, r3.xyzx
mov r1.w, r5.x
mov r2.w, r5.y
mov r3.w, r5.z
mov r4.xyz, v0.xyzx
mov r4.w, l(1.0)
dp4 r0.x, r1.xyzw, r4.xyzw
dp4 r0.y, r2.xyzw, r4.xyzw
dp4 r0.z, r3.xyzw, r4.xyzw
mad o1.xyzw, r0.xyzx, l(0.5, 0.5, 0.5, 0.0), l(0.5, 0.5, 0.5, 1.0)
mul r1.xyzw, r0.yyyy, cb0[1].xyzw
mad r1.xyzw, r0.xxxx, cb0[0].xyzw, r1.xyzw
mad r1.xyzw, r0.zzzz, cb0[2].xyzw, r1.xyzw
add o0.xyzw, r1.xyzw, cb0[3].xyzw
ret

// the bones as in the first, the camera by mul and add
vs_4_0
in  v0.xyz  PLACE 0
in  v1.xy   BONE 0 uint
in  v2.xy   WEIGHT 0
out o0.xyzw SV_Position 0
dcl_constantbuffer cb0[4], immediateIndexed
dcl_constantbuffer cb1[24], dynamicIndexed
dcl_input v0.xyz
dcl_input v1.xy
dcl_input v2.xy
dcl_output_siv o0.xyzw, position
dcl_temps 5
imul null, r0.xy, v1.xyxx, l(3, 3, 0, 0)
mul r1.xyzw, v2.yyyy, cb1[r0.y + 0].xyzw
mad r1.xyzw, cb1[r0.x + 0].xyzw, v2.xxxx, r1.xyzw
mul r2.xyzw, v2.yyyy, cb1[r0.y + 1].xyzw
mad r2.xyzw, cb1[r0.x + 1].xyzw, v2.xxxx, r2.xyzw
mul r3.xyzw, v2.yyyy, cb1[r0.y + 2].xyzw
mad r3.xyzw, cb1[r0.x + 2].xyzw, v2.xxxx, r3.xyzw
mov r4.xyz, v0.xyzx
mov r4.w, l(1.0)
dp4 r0.x, r1.xyzw, r4.xyzw
dp4 r0.y, r2.xyzw, r4.xyzw
dp4 r0.z, r3.xyzw, r4.xyzw
mul r1.xyzw, r0.xxxx, cb0[0].xyzw
mul r2.xyzw, r0.yyyy, cb0[1].xyzw
add r1.xyzw, r1.xyzw, r2.xyzw
mul r2.xyzw, r0.zzzz, cb0[2].xyzw
add r1.xyzw, r1.xyzw, r2.xyzw
add o0.xyzw, r1.xyzw, cb0[3].xyzw
ret

ps_4_0
out o0.xyzw SV_Target 0
dcl_output o0.xyzw
mov o0.xyzw, l(1.0, 1.0, 1.0, 1.0)
ret
