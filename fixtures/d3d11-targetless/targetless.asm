// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-targetless/targetless.asm: targetless.c's shaders, in the assembly of tools/dxbc-wgsl/dxbc-asm.mjs
// (../d3d11-draws/header.mjs makes them bytes). A pixel n is y * 16 + x. cb0[0] = (base, add, scale, 0), floats;
// cb0[1] = (number, slice, level, 0), whole numbers.
// a triangle over the whole viewport, from the vertex's number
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

// items: element n of the structured buffer u1 = (0, 0, n + base, 1)
ps_5_0
in  v0.xyzw SV_Position 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_uav_structured u1, 16
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_temps 3
ftou r0.xy, v0.xyxx
mov r0.zw, l(0, 0, 0, 0)
imad r1.x, r0.y, l(16), r0.x
utof r2.x, r1.x
add r2.z, r2.x, cb0[0].x
mov r2.xyw, l(0.0, 0.0, 0.0, 1.0)
store_structured u1.xyzw, r1.x, l(0), r2.xyzw
ret

// two: the same, and word n of the raw buffer u2 = n + number; it has a colour of whole numbers, which goes nowhere
ps_5_0
in  v0.xyzw SV_Position 0
out o0.xyzw SV_Target 0 uint
dcl_constantbuffer cb0[2], immediateIndexed
dcl_uav_structured u1, 16
dcl_uav_raw u2
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_output o0.xyzw
dcl_temps 3
ftou r0.xy, v0.xyxx
mov r0.zw, l(0, 0, 0, 0)
imad r1.x, r0.y, l(16), r0.x
utof r2.x, r1.x
add r2.z, r2.x, cb0[0].x
mov r2.xyw, l(0.0, 0.0, 0.0, 1.0)
store_structured u1.xyzw, r1.x, l(0), r2.xyzw
iadd r2.x, r1.x, cb0[1].x
ishl r2.y, r1.x, l(2)
store_raw u2.x, r2.y, r2.x
mov o0.xyzw, l(1, 2, 3, 4)
ret

// carry: element 64 + n of u1 = (0, 0, element 63 - n's z + base, 1)
ps_5_0
in  v0.xyzw SV_Position 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_uav_structured u1, 16
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_temps 3
ftou r0.xy, v0.xyxx
mov r0.zw, l(0, 0, 0, 0)
imad r1.x, r0.y, l(16), r0.x
iadd r1.y, -r1.x, l(63)
ld_structured r2.x, r1.y, l(8), u1.xxxx
add r2.z, r2.x, cb0[0].x
mov r2.xyw, l(0.0, 0.0, 0.0, 1.0)
iadd r1.y, r1.x, l(64)
store_structured u1.xyzw, r1.y, l(0), r2.xyzw
ret

// count: one more in the first word of the raw buffer u1; [earlydepthstencil]
ps_5_0
in  v0.xyzw SV_Position 0
dcl_globalFlags refactoringAllowed | forceEarlyDepthStencil
dcl_uav_raw u1
atomic_iadd u1, l(0), l(1)
ret

// typed: element n of the typed buffer u1 = n + number
ps_5_0
in  v0.xyzw SV_Position 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_uav_typed_buffer (uint,uint,uint,uint) u1
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_temps 3
ftou r0.xy, v0.xyxx
mov r0.zw, l(0, 0, 0, 0)
imad r1.x, r0.y, l(16), r0.x
iadd r2.xyzw, r1.xxxx, cb0[1].xxxx
store_uav_typed u1.xyzw, r1.xxxx, r2.xyzw
ret

// plus: word n of the raw buffer u1 = itself + number
ps_5_0
in  v0.xyzw SV_Position 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_uav_raw u1
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_temps 3
ftou r0.xy, v0.xyxx
mov r0.zw, l(0, 0, 0, 0)
imad r1.x, r0.y, l(16), r0.x
ishl r1.y, r1.x, l(2)
ld_raw r2.x, r1.y, u1.xxxx
iadd r2.x, r2.x, cb0[1].x
store_raw u1.x, r1.y, r2.x
ret

// image: texel (x, y) of u1 = n * scale + base, four times
ps_5_0
in  v0.xyzw SV_Position 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_uav_typed_texture2d (float,float,float,float) u1
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_temps 3
ftou r0.xy, v0.xyxx
mov r0.zw, l(0, 0, 0, 0)
imad r1.x, r0.y, l(16), r0.x
utof r2.x, r1.x
mad r2.xyzw, r2.xxxx, cb0[0].zzzz, cb0[0].xxxx
store_uav_typed u1.xyzw, r0.xyyy, r2.xyzw
ret

// whole: the same of whole numbers: n + number
ps_5_0
in  v0.xyzw SV_Position 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_uav_typed_texture2d (uint,uint,uint,uint) u1
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_temps 3
ftou r0.xy, v0.xyxx
mov r0.zw, l(0, 0, 0, 0)
imad r1.x, r0.y, l(16), r0.x
iadd r2.xyzw, r1.xxxx, cb0[1].xxxx
store_uav_typed u1.xyzw, r0.xyyy, r2.xyzw
ret

// voxels: texel (x, y, slice) of the volume u1 = n + number
ps_5_0
in  v0.xyzw SV_Position 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_uav_typed_texture3d (uint,uint,uint,uint) u1
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_temps 3
ftou r0.xy, v0.xyxx
mov r0.zw, l(0, 0, 0, 0)
imad r1.x, r0.y, l(16), r0.x
mov r0.z, cb0[1].y
iadd r2.xyzw, r1.xxxx, cb0[1].xxxx
store_uav_typed u1.xyzw, r0.xyzz, r2.xyzw
ret

// most: texel (x, y) of u1 = the larger of itself and n + number, at once (InterlockedMax)
ps_5_0
in  v0.xyzw SV_Position 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_uav_typed_texture2d (uint,uint,uint,uint) u1
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_temps 3
ftou r0.xy, v0.xyxx
mov r0.zw, l(0, 0, 0, 0)
imad r1.x, r0.y, l(16), r0.x
iadd r2.x, r1.x, cb0[1].x
atomic_umax u1, r0.xyyy, r2.x
ret

// fill: the colour base
ps_5_0
in  v0.xyzw SV_Position 0
out o0.xyzw SV_Target 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_output o0.xyzw
dcl_temps 3
ftou r0.xy, v0.xyxx
mov r0.zw, l(0, 0, 0, 0)
imad r1.x, r0.y, l(16), r0.x
mov o0.xyzw, cb0[0].xxxx
ret

// show: texel (x, y) of t0's level + add
ps_5_0
in  v0.xyzw SV_Position 0
out o0.xyzw SV_Target 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_resource_texture2d (float,float,float,float) t0
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_output o0.xyzw
dcl_temps 3
ftou r0.xy, v0.xyxx
mov r0.zw, l(0, 0, 0, 0)
imad r1.x, r0.y, l(16), r0.x
mov r0.w, cb0[1].z
ld r2.xyzw, r0.xyzw, t0.xyzw
add o0.xyzw, r2.xxxx, cb0[0].yyyy
ret

// show_whole: the same of whole numbers
ps_5_0
in  v0.xyzw SV_Position 0
out o0.xyzw SV_Target 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_resource_texture2d (uint,uint,uint,uint) t0
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_output o0.xyzw
dcl_temps 3
ftou r0.xy, v0.xyxx
mov r0.zw, l(0, 0, 0, 0)
imad r1.x, r0.y, l(16), r0.x
mov r0.w, cb0[1].z
ld r2.xyzw, r0.xyzw, t0.xyzw
utof r2.x, r2.x
add o0.xyzw, r2.xxxx, cb0[0].yyyy
ret

// show_volume: texel (x, y, slice) of the volume t0's level + add
ps_5_0
in  v0.xyzw SV_Position 0
out o0.xyzw SV_Target 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_resource_texture3d (float,float,float,float) t0
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_output o0.xyzw
dcl_temps 3
ftou r0.xy, v0.xyxx
mov r0.zw, l(0, 0, 0, 0)
imad r1.x, r0.y, l(16), r0.x
mov r0.w, cb0[1].z
mov r0.z, cb0[1].y
ld r2.xyzw, r0.xyzw, t0.xyzw
add o0.xyzw, r2.xxxx, cb0[0].yyyy
ret

// show_array: texel (x, y) of the array t0's slice and level + add
ps_5_0
in  v0.xyzw SV_Position 0
out o0.xyzw SV_Target 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_resource_texture2darray (float,float,float,float) t0
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_output o0.xyzw
dcl_temps 3
ftou r0.xy, v0.xyxx
mov r0.zw, l(0, 0, 0, 0)
imad r1.x, r0.y, l(16), r0.x
mov r0.w, cb0[1].z
mov r0.z, cb0[1].y
ld r2.xyzw, r0.xyzw, t0.xyzw
add o0.xyzw, r2.xxxx, cb0[0].yyyy
ret

// both: show, and texel (x, y) of u1 = base
ps_5_0
in  v0.xyzw SV_Position 0
out o0.xyzw SV_Target 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_resource_texture2d (float,float,float,float) t0
dcl_uav_typed_texture2d (float,float,float,float) u1
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_output o0.xyzw
dcl_temps 3
ftou r0.xy, v0.xyxx
mov r0.zw, l(0, 0, 0, 0)
imad r1.x, r0.y, l(16), r0.x
mov r0.w, cb0[1].z
ld r2.xyzw, r0.xyzw, t0.xyzw
store_uav_typed u1.xyzw, r0.xyyy, cb0[0].xxxx
add o0.xyzw, r2.xxxx, cb0[0].yyyy
ret

// compared: 1 where base is no more than the depth t0 in its middle, else 0, + add
ps_5_0
in  v0.xyzw SV_Position 0
out o0.xyzw SV_Target 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_sampler s0, mode_comparison
dcl_resource_texture2d (float,float,float,float) t0
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_output o0.xyzw
dcl_temps 3
ftou r0.xy, v0.xyxx
mov r0.zw, l(0, 0, 0, 0)
imad r1.x, r0.y, l(16), r0.x
sample_c_lz r2.x, l(0.5, 0.5, 0.0, 0.0), t0.xxxx, s0, cb0[0].x
add o0.xyzw, r2.xxxx, cb0[0].yyyy
ret

// twice, a compute shader: word n of the raw buffer u0 = itself * 2 + 1
cs_5_0
dcl_uav_raw u0
dcl_input vThreadID.x
dcl_thread_group 64, 1, 1
dcl_temps 1
ishl r0.x, vThreadID.x, l(2)
ld_raw r0.y, r0.x, u0.xxxx
imad r0.y, r0.y, l(2), l(1)
store_raw u0.x, r0.x, r0.y
ret

// copied, a compute shader: texel (x, y) of u0 = t0's + add
cs_5_0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_resource_texture2d (float,float,float,float) t0
dcl_uav_typed_texture2d (float,float,float,float) u0
dcl_input vThreadID.xy
dcl_thread_group 16, 4, 1
dcl_temps 2
mov r0.xy, vThreadID.xyxx
mov r0.zw, l(0, 0, 0, 0)
ld r1.xyzw, r0.xyzw, t0.xyzw
add r1.xyzw, r1.xxxx, cb0[0].yyyy
store_uav_typed u0.xyzw, vThreadID.xyyy, r1.xyzw
ret

// layered: cover, its layer the instance's number
vs_5_0
in  v0.x SV_VertexID 0
in  v1.x SV_InstanceID 0
out o0.xyzw SV_Position 0
out o1.x    SV_RenderTargetArrayIndex 0 uint
dcl_input_sgv v0.x, vertex_id
dcl_input_sgv v1.x, instance_id
dcl_output_siv o0.xyzw, position
dcl_output_siv o1.x, rendertarget_array_index
dcl_temps 1
ishl r0.x, v0.x, l(1)
and r0.x, r0.x, l(2)
and r0.y, v0.x, l(2)
utof r0.xy, r0.xyxx
mad o0.xy, r0.xyxx, l(2.0, -2.0, 0.0, 0.0), l(-1.0, 1.0, 0.0, 0.0)
mov o0.zw, l(0.0, 0.0, 0.0, 1.0)
mov o1.x, v1.x
ret

// thrice: texel (x, y) of u1 = itself * 3 + number, which rests on the order of the draws
ps_5_0
in  v0.xyzw SV_Position 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_uav_typed_texture2d (uint,uint,uint,uint) u1
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_temps 3
ftou r0.xy, v0.xyxx
mov r0.zw, l(0, 0, 0, 0)
ld_uav_typed r2.xyzw, r0.xyyy, u1.xyzw
imad r2.xyzw, r2.xxxx, l(3, 3, 3, 3), cb0[1].xxxx
store_uav_typed u1.xyzw, r0.xyyy, r2.xyzw
ret

// thrice_most: the same of a texture it has atomics on too
ps_5_0
in  v0.xyzw SV_Position 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_uav_typed_texture2d (uint,uint,uint,uint) u1
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_temps 3
ftou r0.xy, v0.xyxx
mov r0.zw, l(0, 0, 0, 0)
ld_uav_typed r2.xyzw, r0.xyyy, u1.xyzw
imad r2.xyzw, r2.xxxx, l(3, 3, 3, 3), cb0[1].xxxx
store_uav_typed u1.xyzw, r0.xyyy, r2.xyzw
atomic_umax u1, r0.xyyy, l(0)
ret

// deep: count, and a depth of its own
ps_5_0
in  v0.xyzw SV_Position 0
out oDepth SV_Depth 0
dcl_uav_raw u1
dcl_output oDepth
atomic_iadd u1, l(0), l(1)
mov oDepth, l(0.5)
ret

// deep_fill: fill, and a depth of its own
ps_5_0
in  v0.xyzw SV_Position 0
out o0.xyzw SV_Target 0
out oDepth SV_Depth 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_output o0.xyzw
dcl_output oDepth
mov o0.xyzw, cb0[0].xxxx
mov oDepth, l(0.5)
ret

// more: texel (x, y) of u1 = t0's + number
ps_5_0
in  v0.xyzw SV_Position 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_resource_texture2d (uint,uint,uint,uint) t0
dcl_uav_typed_texture2d (uint,uint,uint,uint) u1
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_temps 3
ftou r0.xy, v0.xyxx
mov r0.zw, l(0, 0, 0, 0)
ld r2.xyzw, r0.xyzw, t0.xyzw
iadd r2.xyzw, r2.xxxx, cb0[1].xxxx
store_uav_typed u1.xyzw, r0.xyyy, r2.xyzw
ret

// pair: texel (x, y) of u1 and of u2 = number
ps_5_0
in  v0.xyzw SV_Position 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_uav_typed_texture2d (uint,uint,uint,uint) u1
dcl_uav_typed_texture2d (uint,uint,uint,uint) u2
dcl_input_ps_siv linear noperspective v0.xy, position
dcl_temps 3
ftou r0.xy, v0.xyxx
mov r0.zw, l(0, 0, 0, 0)
store_uav_typed u1.xyzw, r0.xyyy, cb0[1].xxxx
store_uav_typed u2.xyzw, r0.xyyy, cb0[1].xxxx
ret

// more, a compute shader: texel (x, y) of u0 = t0's + number
cs_5_0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_resource_texture2d (uint,uint,uint,uint) t0
dcl_uav_typed_texture2d (uint,uint,uint,uint) u0
dcl_input vThreadID.xy
dcl_thread_group 16, 4, 1
dcl_temps 2
mov r0.xy, vThreadID.xyxx
mov r0.zw, l(0, 0, 0, 0)
ld r1.xyzw, r0.xyzw, t0.xyzw
iadd r1.xyzw, r1.xxxx, cb0[1].xxxx
store_uav_typed u0.xyzw, vThreadID.xyyy, r1.xyzw
ret
