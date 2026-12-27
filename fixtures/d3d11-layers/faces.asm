// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-layers/faces.asm: faces.c's shaders, in the assembly of tools/dxbc-wgsl/dxbc-asm.mjs.

// a vertex moved by its instance, which chooses the layer
vs_5_0
in  v0.xyzw POSITION 0
in  v1.xyzw EXTRA 0
in  v2.x    LAYER 0 uint
in  v3.xyz  MOVE 0
out o0.xyzw SV_Position 0
out o1.xyzw TEXCOORD 0
out o2.x    SV_RenderTargetArrayIndex 0 uint
dcl_constantbuffer cb0[1], immediateIndexed
dcl_input v0.xyzw
dcl_input v1.xyzw
dcl_input v2.x
dcl_input v3.xyz
dcl_output_siv o0.xyzw, position
dcl_output o1.xyzw
dcl_output_siv o2.x, rendertarget_array_index
dcl_temps 1
mad r0.xyz, v3.xyzx, v0.wwww, v0.xyzx
mul o0.xyz, r0.xyzx, cb0[0].xyzx
mov o0.w, v0.w
mov o1.xyzw, v1.xyzw
mov o2.x, v2.x
ret

// ... with two clip distances
vs_5_0
in  v0.xyzw POSITION 0
in  v1.xyzw EXTRA 0
in  v2.x    LAYER 0 uint
in  v3.xyz  MOVE 0
out o0.xyzw SV_Position 0
out o1.xyzw TEXCOORD 0
out o2.x    SV_RenderTargetArrayIndex 0 uint
out o3.xy   SV_ClipDistance 0
dcl_constantbuffer cb0[1], immediateIndexed
dcl_input v0.xyzw
dcl_input v1.xyzw
dcl_input v2.x
dcl_input v3.xyz
dcl_output_siv o0.xyzw, position
dcl_output o1.xyzw
dcl_output_siv o2.x, rendertarget_array_index
dcl_output_siv o3.xy, clip_distance
dcl_temps 1
mad r0.xyz, v3.xyzx, v0.wwww, v0.xyzx
mul o0.xyz, r0.xyzx, cb0[0].xyzx
mov o0.w, v0.w
mov o1.xyzw, v1.xyzw
mov o2.x, v2.x
mov o3.xy, v1.zwzz
ret

// ... with seven
vs_5_0
in  v0.xyzw POSITION 0
in  v1.xyzw EXTRA 0
in  v2.x    LAYER 0 uint
in  v3.xyz  MOVE 0
out o0.xyzw SV_Position 0
out o1.xyzw TEXCOORD 0
out o2.x    SV_RenderTargetArrayIndex 0 uint
out o3.xyzw SV_ClipDistance 0
out o4.xyz  SV_ClipDistance 1
dcl_constantbuffer cb0[1], immediateIndexed
dcl_input v0.xyzw
dcl_input v1.xyzw
dcl_input v2.x
dcl_input v3.xyz
dcl_output_siv o0.xyzw, position
dcl_output o1.xyzw
dcl_output_siv o2.x, rendertarget_array_index
dcl_output_siv o3.xyzw, clip_distance
dcl_output_siv o4.xyz, clip_distance
dcl_temps 1
mad r0.xyz, v3.xyzx, v0.wwww, v0.xyzx
mul o0.xyz, r0.xyzx, cb0[0].xyzx
mov o0.w, v0.w
mov o1.xyzw, v1.xyzw
mov o2.x, v2.x
mov o3.xyzw, v1.zwzw
mov o4.xyz, v1.zwzz
ret

// ... and no layer
vs_5_0
in  v0.xyzw POSITION 0
in  v3.xyz  MOVE 0
out o0.xyzw SV_Position 0
dcl_constantbuffer cb0[1], immediateIndexed
dcl_input v0.xyzw
dcl_input v3.xyz
dcl_output_siv o0.xyzw, position
dcl_temps 1
mad r0.xyz, v3.xyzx, v0.wwww, v0.xyzx
mul o0.xyz, r0.xyzx, cb0[0].xyzx
mov o0.w, v0.w
ret

// leaves out a pixel in seven, by its place
ps_5_0
in  v0.xyzw SV_Position 0
in  v1.xyzw TEXCOORD 0
in  v2.x    SV_RenderTargetArrayIndex 0 uint
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_temps 1
ftou r0.xy, v0.xyxx
iadd r0.x, r0.x, r0.y
udiv null, r0.x, r0.x, l(7)
discard_z r0.x
ret

// ... those of the pairs of rows in which a number changes
ps_5_0
in  v0.xyzw SV_Position 0
in  v1.xyzw TEXCOORD 0
in  v2.x    SV_RenderTargetArrayIndex 0 uint
dcl_input_ps linear v1.xyzw
dcl_temps 1
round_ni r0.x, v1.y
deriv_rty r0.x, r0.x
ne r0.x, r0.x, l(0.0)
discard_nz r0.x
ret

// ... every second column, which of them by the layer
ps_5_0
in  v0.xyzw SV_Position 0
in  v1.xyzw TEXCOORD 0
in  v2.x    SV_RenderTargetArrayIndex 0 uint
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_input_ps_siv constant v2.x, rendertarget_array_index
dcl_temps 1
ftou r0.x, v0.x
iadd r0.x, r0.x, v2.x
and r0.x, r0.x, l(1)
discard_nz r0.x
ret

// writes a depth, by the row
ps_5_0
in  v0.xyzw SV_Position 0
in  v1.xyzw TEXCOORD 0
in  v2.x    SV_RenderTargetArrayIndex 0 uint
out oDepth  SV_Depth 0
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_output oDepth
mul oDepth, v0.y, l(0.0078125)
ret

// a colour
ps_5_0
in  v0.xyzw SV_Position 0
in  v1.xyzw TEXCOORD 0
in  v2.x    SV_RenderTargetArrayIndex 0 uint
out o0.x    SV_Target 0
dcl_output o0.x
mov o0.x, l(0.75)
ret

// a triangle over the whole viewport, at a depth of 0.5
vs_5_0
in  v0.x SV_VertexID 0
out o0.xyzw SV_Position 0
dcl_input_sgv v0.x, vertex_id
dcl_output_siv o0.xyzw, position
dcl_temps 1
ishl r0.x, v0.x, l(1)
mov r0.y, v0.x
and r0.xy, r0.xyxx, l(2, 2, 2, 2)
utof r0.xy, r0.xyxx
mad o0.xy, r0.xyxx, l(2.0, -2.0, 0.0, 0.0), l(-1.0, 1.0, 0.0, 0.0)
mov o0.zw, l(0.0, 0.0, 0.5, 1.0)
ret

// what is in a layer: cb0[0] is the layer, the level and the first row of the viewport
ps_5_0
in  v0.xyzw SV_Position 0
out o0.x    SV_Target 0
dcl_constantbuffer cb0[1], immediateIndexed
dcl_resource_texture2darray (float,float,float,float) t0
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_output o0.x
dcl_temps 1
ftoi r0.xy, v0.xyxx
iadd r0.y, r0.y, -cb0[0].z
mov r0.zw, cb0[0].xxxy
ld r0.x, r0.xyzw, t0.xyzw
mov o0.x, r0.x
ret

// a number, where the tests pass
ps_5_0
in  v0.xyzw SV_Position 0
out o0.x    SV_Target 0
dcl_output o0.x
mov o0.x, l(1.0)
ret

// counts the pixels it runs for, and leaves out every second
ps_5_0
in  v0.xyzw SV_Position 0
in  v1.xyzw TEXCOORD 0
in  v2.x    SV_RenderTargetArrayIndex 0 uint
dcl_uav_raw u1
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_temps 1
atomic_iadd u1, l(0), l(1)
ftou r0.x, v0.x
and r0.x, r0.x, l(1)
discard_nz r0.x
ret
