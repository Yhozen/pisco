// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-writes/writes.asm: writes.c's shaders, in the assembly of tools/dxbc-wgsl/dxbc-asm.mjs
// (../d3d11-draws/header.mjs makes them bytes). The target is 16 x 4 pixels of one float, a buffer has 64 elements of 16
// bytes: one a pixel, numbered from the target's first. cb0[0].x is added to what is written, cb0[0].y to what is drawn.
// This one: a triangle over the whole target, from the vertex's number
vs_5_0
in  v0.x SV_VertexID 0
out o0.xyzw SV_Position 0
dcl_input_sgv v0.x, vertex_id
dcl_output_siv o0.xyzw, position
dcl_temps 1
ishl r0.x, v0.x, l(1)
and r0.x, r0.x, l(2)
and r0.y, v0.x, l(2)
utof r0.xy, r0.xyxx
mad o0.xy, r0.xyxx, l(2.0, -2.0, 0.0, 0.0), l(-1.0, 1.0, 0.0, 0.0)
mov o0.zw, l(0.0, 0.0, 0.0, 1.0)
ret

// a point a vertex: its place (xy) and its tag (z)
vs_5_0
in  v0.xyzw POSITION 0
out o0.xyzw SV_Position 0
out o1.x TEXCOORD 0
dcl_input v0.xyzw
dcl_output_siv o0.xyzw, position
dcl_output o1.x
mov o0.xy, v0.xyxx
mov o0.zw, l(0.0, 0.0, 0.0, 1.0)
mov o1.x, v0.z
ret

// a point a vertex, on the pixel of the vertex's number, which is its tag
vs_5_0
in  v0.x SV_VertexID 0
out o0.xyzw SV_Position 0
out o1.x TEXCOORD 0
dcl_input_sgv v0.x, vertex_id
dcl_output_siv o0.xyzw, position
dcl_output o1.x
dcl_temps 1
and r0.x, v0.x, l(15)
ushr r0.y, v0.x, l(4)
utof r0.xy, r0.xyxx
mad o0.xy, r0.xyxx, l(0.125, -0.5, 0.0, 0.0), l(-0.9375, 0.75, 0.0, 0.0)
mov o0.zw, l(0.0, 0.0, 0.0, 1.0)
utof o1.x, v0.x
ret

// writes the structured buffer u1: element n = (0, 0, n + cb0[0].x, 1). It has no colour
ps_5_0
in  v0.xyzw SV_Position 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_uav_structured u1, 16
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_temps 2
ftou r0.xy, v0.xyxx
imad r0.x, r0.y, l(16), r0.x
utof r1.x, r0.x
add r1.z, r1.x, cb0[0].x
mov r1.xyw, l(0.0, 0.0, 0.0, 1.0)
store_structured u1.xyzw, r0.x, l(0), r1.xyzw
ret

// the same, tested before it runs ([earlydepthstencil])
ps_5_0
in  v0.xyzw SV_Position 0
dcl_globalFlags refactoringAllowed | forceEarlyDepthStencil
dcl_constantbuffer cb0[2], immediateIndexed
dcl_uav_structured u1, 16
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_temps 2
ftou r0.xy, v0.xyxx
imad r0.x, r0.y, l(16), r0.x
utof r1.x, r0.x
add r1.z, r1.x, cb0[0].x
mov r1.xyw, l(0.0, 0.0, 0.0, 1.0)
store_structured u1.xyzw, r0.x, l(0), r1.xyzw
ret

// writes vertices into the raw buffer u1: n's place is pixel n's middle, its tag n + cb0[0].x
ps_5_0
in  v0.xyzw SV_Position 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_uav_raw u1
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_temps 2
ftou r0.xy, v0.xyxx
imad r0.x, r0.y, l(16), r0.x
utof r1.x, r0.x
add r1.z, r1.x, cb0[0].x
mad r1.xy, v0.xyxx, l(0.125, -0.5, 0.0, 0.0), l(-1.0, 1.0, 0.0, 0.0)
mov r1.w, l(1.0)
ishl r0.x, r0.x, l(4)
store_raw u1.xyzw, r0.x, r1.xyzw
ret

// writes indices into the raw buffer u1: word n = n + cb0[1].x
ps_5_0
in  v0.xyzw SV_Position 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_uav_raw u1
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_temps 2
ftou r0.xy, v0.xyxx
imad r0.x, r0.y, l(16), r0.x
imad r1.xyzw, r0.xxxx, l(4, 4, 4, 4), l(0, 1, 2, 3)
iadd r1.xyzw, r1.xyzw, cb0[1].xxxx
ishl r0.x, r0.x, l(4)
store_raw u1.xyzw, r0.x, r1.xyzw
ret

// writes a draw's arguments, cb0[1], at the start of the raw buffer u1
ps_5_0
in  v0.xyzw SV_Position 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_uav_raw u1
store_raw u1.xyzw, l(0), cb0[1].xyzw
ret

// draws element n of the structured buffer t0: its tag + cb0[0].y
ps_5_0
in  v0.xyzw SV_Position 0
out o0.xyzw SV_Target 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_resource_structured t0, 16
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_output o0.xyzw
dcl_temps 1
ftou r0.xy, v0.xyxx
imad r0.x, r0.y, l(16), r0.x
ld_structured r0.x, r0.x, l(8), t0.xxxx
add o0.xyzw, r0.xxxx, cb0[0].yyyy
ret

// both: draws element n of t0 as the one above, and writes element n of u1 as the first pixel shader
ps_5_0
in  v0.xyzw SV_Position 0
out o0.xyzw SV_Target 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_resource_structured t0, 16
dcl_uav_structured u1, 16
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_output o0.xyzw
dcl_temps 3
ftou r0.xy, v0.xyxx
imad r0.x, r0.y, l(16), r0.x
ld_structured r2.x, r0.x, l(8), t0.xxxx
utof r1.x, r0.x
add r1.z, r1.x, cb0[0].x
mov r1.xyw, l(0.0, 0.0, 0.0, 1.0)
store_structured u1.xyzw, r0.x, l(0), r1.xyzw
add o0.xyzw, r2.xxxx, cb0[0].yyyy
ret

// draws a point's tag + cb0[0].y
ps_5_0
in  v0.xyzw SV_Position 0
in  v1.x TEXCOORD 0
out o0.xyzw SV_Target 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_input_ps linear v1.x
dcl_output o0.xyzw
add o0.xyzw, v1.xxxx, cb0[0].yyyy
ret
