// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-draws/pull.asm: part 6's shaders, in the assembly of tools/dxbc-wgsl/dxbc-asm.mjs (header.mjs makes
// them bytes for draws.c). A vertex shader that reads 11 structured buffers: of element cb0[0].x of t0 (72 bytes) the
// third and the last word, and the sum of the first elements of the ten others
vs_5_0
in  v0.xyz POSITION 0
in  v1.xy TEXCOORD 0
out o0.xyzw SV_Position 0
out o1.xyzw TEXCOORD 0
dcl_constantbuffer cb0[1], immediateIndexed
dcl_resource_structured t0, 72
dcl_resource_structured t1, 4
dcl_resource_structured t2, 4
dcl_resource_structured t3, 4
dcl_resource_structured t4, 4
dcl_resource_structured t5, 4
dcl_resource_structured t6, 4
dcl_resource_structured t7, 4
dcl_resource_structured t8, 4
dcl_resource_structured t9, 4
dcl_resource_structured t10, 4
dcl_input v0.xyz
dcl_output_siv o0.xyzw, position
dcl_output o1.xyzw
dcl_temps 2
mov o0.xyz, v0.xyzx
mov o0.w, l(1.0)
ld_structured r0.x, cb0[0].x, l(8), t0.xxxx
ld_structured r0.y, cb0[0].x, l(68), t0.xxxx
mov o1.xy, r0.xyxx
ld_structured r0.x, l(0), l(0), t1.xxxx
ld_structured r1.x, l(0), l(0), t2.xxxx
add r0.x, r0.x, r1.x
ld_structured r1.x, l(0), l(0), t3.xxxx
add r0.x, r0.x, r1.x
ld_structured r1.x, l(0), l(0), t4.xxxx
add r0.x, r0.x, r1.x
ld_structured r1.x, l(0), l(0), t5.xxxx
add r0.x, r0.x, r1.x
ld_structured r1.x, l(0), l(0), t6.xxxx
add r0.x, r0.x, r1.x
ld_structured r1.x, l(0), l(0), t7.xxxx
add r0.x, r0.x, r1.x
ld_structured r1.x, l(0), l(0), t8.xxxx
add r0.x, r0.x, r1.x
ld_structured r1.x, l(0), l(0), t9.xxxx
add r0.x, r0.x, r1.x
ld_structured r1.x, l(0), l(0), t10.xxxx
add o1.z, r0.x, r1.x
mov o1.w, l(1.0)
ret

ps_5_0
in  v0.xyzw SV_Position 0
in  v1.xyzw TEXCOORD 0
out o0.xyzw SV_Target 0
dcl_input_ps linear v1.xyzw
dcl_output o0.xyzw
mov o0.xyzw, v1.xyzw
ret
