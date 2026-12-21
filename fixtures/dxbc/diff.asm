// SPDX-License-Identifier: GPL-2.0-or-later
// Shaders of our own for tests/dxbcdiff.sh, written by hand in the assembly of tools/dxbc-wgsl/dxbc-asm.mjs (there is
// no Microsoft compiler on the machines that run it): the shapes a game's shaders have that random ones rarely reach.

// a blur: taps from inputs addressed by a register (dcl_indexRange), in a loop
ps_4_0
in  v0.xyzw TEXCOORD 0
in  v1.xyzw TEXCOORD 1
in  v2.xyzw TEXCOORD 2
in  v3.xyzw TEXCOORD 3
out o0.xyzw SV_Target 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_sampler s0, mode_default
dcl_resource_texture2d (float,float,float,float) t0
dcl_input_ps linear v0.xyzw
dcl_input_ps linear v1.xyzw
dcl_input_ps linear v2.xyzw
dcl_input_ps linear v3.xyzw
dcl_output o0.xyzw
dcl_indexrange v0.xyzw, 4
dcl_temps 4
mov r0.xyzw, l(0, 0, 0, 0)
mov r1.y, l(0)
loop
ige r1.z, r1.y, l(4)
breakc_nz r1.z
sample_l r2.xyzw, v[r1.y + 0].xyxx, t0.xyzw, s0, l(0)
sample_l r3.xyzw, v[r1.y + 0].wzww, t0.xyzw, s0, l(0)
mad r0.xyzw, r2.xyzw, cb0[0].xxxx, r0.xyzw
mad r0.xyzw, r3.xyzw, cb0[0].yyyy, r0.xyzw
iadd r1.y, r1.y, l(1)
endloop
mov o0.xyzw, r0.xyzw
ret

// a vertex shader with a clip distance in a register of its own, as the game's
vs_4_0
in  v0.xyzw POSITION 0
in  v1.xyzw TEXCOORD 0
out o0.xyzw SV_Position 0
out o1.x    SV_ClipDistance 0
out o2.xyzw TEXCOORD 0
dcl_constantbuffer cb0[6], immediateIndexed
dcl_input v0.xyzw
dcl_input v1.xyzw
dcl_output_siv o0.xyzw, position
dcl_output_siv o1.x, clip_distance
dcl_output o2.xyzw
dcl_temps 1
dp4 r0.x, v0.xyzw, cb0[0].xyzw
dp4 r0.y, v0.xyzw, cb0[1].xyzw
dp4 r0.z, v0.xyzw, cb0[2].xyzw
dp4 r0.w, v0.xyzw, cb0[3].xyzw
mov o0.xyzw, r0.xyzw
dp4 o1.x, r0.xyzw, cb0[4].xyzw
mul o2.xyzw, v1.xyzw, cb0[5].xyzw
ret

// a pixel shader that reads a clip distance (a varying for WebGPU), the position's w and the face
ps_4_0
in  v0.xyzw SV_Position 0
in  v1.x    SV_ClipDistance 0
in  v1.y    SV_IsFrontFace 0
in  v2.xyzw TEXCOORD 0
out o0.xyzw SV_Target 0
out o1.xyzw SV_Target 1
dcl_input_ps_siv linear noperspective v0.xyzw, position
dcl_input_ps_siv linear v1.x, clip_distance
dcl_input_ps_sgv constant v1.y, is_front_face
dcl_input_ps linear v2.xyzw
dcl_output o0.xyzw
dcl_output o1.xyzw
dcl_temps 2
mul r0.x, v1.x, v0.w
movc r0.y, v1.y, l(1.0), l(-1.0)
mad r0.z, v0.z, l(2.0), v2.x
rcp r0.w, v0.w
mov o0.xyzw, r0.xyzw
and r1.x, v1.y, l(0x3f800000)
mov r1.yzw, v0.xxyz
mov o1.xyzw, r1.xyzw
ret

// shadows: comparisons with texel offsets (the game's 3 x 3 taps), and the level-zero kind
ps_4_0
in  v0.xyzw TEXCOORD 0
out o0.xyzw SV_Target 0
dcl_constantbuffer cb0[1], immediateIndexed
dcl_sampler s0, mode_comparison
dcl_resource_texture2d (float,float,float,float) t0
dcl_input_ps linear v0.xyzw
dcl_output o0.xyzw
dcl_temps 3
mov_sat r0.w, v0.z
sample_c_lz_aoffimmi(-1,-1,0) r1.x, v0.xyxx, t0.xxxx, s0, r0.w
sample_c_lz_aoffimmi(0,-1,0) r1.y, v0.xyxx, t0.xxxx, s0, r0.w
sample_c_lz_aoffimmi(1,-1,0) r1.z, v0.xyxx, t0.xxxx, s0, r0.w
sample_c_lz_aoffimmi(-1,0,0) r2.x, v0.xyxx, t0.xxxx, s0, r0.w
sample_c_lz r2.y, v0.xyxx, t0.xxxx, s0, r0.w
sample_c_lz_aoffimmi(1,1,0) r2.z, v0.xyxx, t0.xxxx, s0, r0.w
sample_c r2.w, v0.xyxx, t0.xxxx, s0, r0.w
dp3 r0.x, r1.xyzx, l(0.25, 0.25, 0.5, 0)
dp3 r0.y, r2.xyzx, l(0.25, 0.25, 0.5, 0)
mov r0.z, r2.w
mov o0.xyzw, r0.xyzw
ret

// texture kinds: cube, 3D, 2D array, 1D; levels; ld; resinfo in its three kinds
ps_5_0
in  v0.xyzw TEXCOORD 0
in  v1.xyzw TEXCOORD 1 uint
out o0.xyzw SV_Target 0
out o1.xyzw SV_Target 1
dcl_sampler s0, mode_default
dcl_resource_texturecube (float,float,float,float) t0
dcl_resource_texture3d (float,float,float,float) t1
dcl_resource_texture2darray (float,float,float,float) t2
dcl_resource_texture1d (float,float,float,float) t3
dcl_resource_texture2d (uint,uint,uint,uint) t4
dcl_input_ps linear v0.xyzw
dcl_input_ps constant v1.xyzw
dcl_output o0.xyzw
dcl_output o1.xyzw
dcl_temps 4
sample_l r0.xyzw, v0.xyzx, t0.xyzw, s0, l(0.0)
sample_l r1.xyzw, v0.yzwx, t1.xyzw, s0, v0.w
add r0.xyzw, r0.xyzw, r1.xyzw
sample_l_aoffimmi(1,0,0) r1.xyzw, v0.zxyw, t2.yxwz, s0, l(1.0)
add r0.xyzw, r0.xyzw, r1.xyzw
sample_aoffimmi(-1,0,0) r1.xyzw, v0.x, t3.xyzw, s0
add o0.xyzw, r0.xyzw, r1.xyzw
and r2.xyzw, v1.xyzw, l(7, 3, 1, 1)
ld r3.xyzw, r2.xyzw, t4.xyzw
resinfo_uint r2.xyzw, v1.w, t2.xyzw
xor r3.xyzw, r3.xyzw, r2.xyzw
resinfo r1.xyzw, l(1), t1.xyzw
resinfo_rcpFloat r0.xyzw, l(5), t0.xyzw
add r0.xyzw, r0.xyzw, r1.xyzw
ftou r0.xyzw, r0.xyzw
iadd o1.xyzw, r0.xyzw, r3.xyzw
ret

// edges: conversions past the ends, NaN in min and max, roots and division of 0 and negatives, saturate, movc and
// swapc with modifiers, an immediate constant buffer and constants addressed by a register
vs_5_0
in  v0.xyzw TEXCOORD 0
in  v1.xyzw TEXCOORD 1 uint
out o0.xyzw SV_Position 0
out o1.xyzw TEXCOORD 0
out o2.xyzw TEXCOORD 1
out o3.xyzw TEXCOORD 2
dcl_immediateConstantBuffer { { 1.0, 2.0, 3.0, 4.0 }, { -1.0, 0.5, 0x7f800000, 0 }, { 7, 8, 9, 10 } }
dcl_constantbuffer cb0[8], dynamicIndexed
dcl_input v0.xyzw
dcl_input v1.xyzw
dcl_output_siv o0.xyzw, position
dcl_output o1.xyzw
dcl_output o2.xyzw
dcl_output o3.xyzw
dcl_temps 4
mul r0.xyzw, v0.xyzw, l(1e10, -1e10, 3e9, 0.5)
ftoi r1.xyzw, r0.xyzw
ftou r2.xyzw, r0.wzyx
min r3.x, v0.x, l(nan)
max r3.y, l(nan), v0.y
rsq r3.z, l(0.0)
sqrt r3.w, -|v0.z|
mov_sat r0.x, r3.z
div r0.y, v0.w, l(0.0)
rcp r0.z, l(-0.0)
movc r0.w, v1.x, -r3.x, -|v0.y|
swapc r1.xy, r2.xy, v1.yzyy, -v0.xyxx, |v0.zwzz|
and r3.x, v1.z, l(1)
add r3.yzw, icb[r3.x + 1].xxyz, l(0, 1.0, 1.0, 1.0)
and r3.x, v1.w, l(7)
mad r3.yzw, cb0[r3.x + 0].xxyz, r3.yyzw, l(0, 0.5, 0.5, 0.5)
mov o0.xyzw, r0.xyzw
mov o1.xyzw, r1.xyzw
mov o2.xyzw, r2.xyzw
mov o3.xyzw, r3.xyzw
ret

// flow: a switch with a case that falls into the next, discards of both kinds, a loop left by break and continue
ps_4_0
in  v0.xyzw TEXCOORD 0
in  v1.xyzw TEXCOORD 1 uint
out o0.xyzw SV_Target 0
dcl_input_ps linear v0.xyzw
dcl_input_ps constant v1.xyzw
dcl_output o0.xyzw
dcl_temps 3
and r0.x, v1.x, l(3)
mov r1.xyzw, v0.xyzw
switch r0.x
case l(0)
case l(1)
add r1.x, r1.x, l(1.0)
break
case l(2)
mul r1.y, r1.y, l(-2.0)
break
default
mov r1.z, l(5.0)
break
endswitch
lt r0.y, v0.w, l(-1.5)
discard_nz r0.y
ge r0.z, v0.z, l(1.75)
discard_z r0.z
mov r2.x, l(0)
mov r2.y, l(0.0)
loop
uge r2.z, r2.x, l(6)
breakc_nz r2.z
iadd r2.x, r2.x, l(1)
and r2.w, r2.x, l(1)
continuec_nz r2.w
add r2.y, r2.y, r1.x
endloop
mov r1.w, r2.y
mov o0.xyzw, r1.xyzw
ret

// derivatives in a pixel shader's quads
ps_5_0
in  v0.xyzw TEXCOORD 0
out o0.xyzw SV_Target 0
out o1.xyzw SV_Target 1
dcl_input_ps linear v0.xyzw
dcl_output o0.xyzw
dcl_output o1.xyzw
dcl_temps 2
mul r0.xyzw, v0.xyzw, v0.yzwx
deriv_rtx r1.xy, r0.xyxx
deriv_rty r1.zw, r0.zzzw
mov o0.xyzw, r1.xyzw
deriv_rtx_coarse r1.x, v0.x
deriv_rty_coarse r1.y, v0.y
deriv_rtx_fine r1.z, r0.z
deriv_rty_fine r1.w, r0.w
mov o1.xyzw, r1.xyzw
ret

// levels of detail: clamped and not, of every kind of texture that has one, and levels taken by them (an alpha test's)
ps_5_0
in  v0.xyzw TEXCOORD 0
out o0.xyzw SV_Target 0
out o1.xyzw SV_Target 1
dcl_sampler s0, mode_default
dcl_resource_texture2d (float,float,float,float) t0
dcl_resource_texture3d (float,float,float,float) t1
dcl_resource_texturecube (float,float,float,float) t2
dcl_resource_texture1d (float,float,float,float) t3
dcl_resource_texture2darray (float,float,float,float) t4
dcl_input_ps linear v0.xyzw
dcl_output o0.xyzw
dcl_output o1.xyzw
dcl_temps 4
mul r0.xyzw, v0.xyzw, l(3.0, 0.75, 1.5, 0.01)
lod r1.xyzw, r0.xyxx, t0.xyzw, s0
lod r2.x, v0.yzwy, t1.yyyy, s0
lod r2.y, v0.xyzx, t2.xyzw, s0
lod r2.z, v0.x, t3.xyyy, s0
lod r2.w, r0.wwzw, t4.yyyy, s0
lod_sat r3.xy, -|v0.wzww|, t0.yxxx, s0
mov o0.xy, r1.xyxx
mov o0.zw, r3.xxxy
mov o1.xyzw, r2.xyzw
ret

ps_4_1
in  v0.xyzw TEXCOORD 0
out o0.xyzw SV_Target 0
dcl_constantbuffer cb0[1], immediateIndexed
dcl_sampler s0, mode_default
dcl_resource_texture2d (float,float,float,float) t0
dcl_input_ps linear v0.xyzw
dcl_output o0.xyzw
dcl_temps 2
lod r0.z, v0.xyxx, t0.yyyy, s0
mul r0.z, r0.z, cb0[0].x
lod r0.w, v0.zwzz, t0.xxxx, s0
sample_l r1.xyzw, v0.xyxx, t0.wxyz, s0, r0.z
mov o0.x, r1.x
mov o0.yzw, r0.zzwz
lt r1.y, r0.w, l(-1.0)
discard_nz r1.y
ret
