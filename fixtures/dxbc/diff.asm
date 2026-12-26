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

// a table (an immediate constant buffer) with a NaN, infinities and the largest floats, read at constant places, where
// WGSL could compute with it while it makes the shader and refuses what is not finite, and at places of a register;
// rows past its end, by a constant and by a register, read 0
ps_5_0
in  v0.xyzw TEXCOORD 0
in  v1.xyzw TEXCOORD 1 uint
out o0.xyzw SV_Target 0
out o1.xyzw SV_Target 1
out o2.xyzw SV_Target 2 uint
out o3.xyzw SV_Target 3 uint
dcl_immediateConstantBuffer { { 1.0, 0, 0x7fc00000, 0x7f800000 }, { 0xff800000, 0x7f7fffff, 0xff7fffff, 0x00000001 }, { -4.0, 0.5, 3, 0xffffffff } }
dcl_input_ps constant v0.xyzw
dcl_input_ps constant v1.xyzw
dcl_output o0.xyzw
dcl_output o1.xyzw
dcl_output o2.xyzw
dcl_output o3.xyzw
dcl_temps 4
mov r0.xyzw, icb[0].xyzw
div r1.x, icb[0].x, icb[0].y
sqrt r1.y, icb[2].x
add r1.z, icb[1].y, icb[1].y
mul r1.w, icb[1].z, icb[1].y
mad r2.xyzw, icb[0].zwxy, icb[1].xyzw, icb[2].wzyx
exp r3.x, icb[1].y
log r3.y, icb[0].y
ftoi r3.z, icb[0].z
ftou r3.w, icb[0].w
udiv r0.z, r0.w, icb[2].w, icb[0].y
xor r0.xyzw, r0.xyzw, r1.xyzw
xor r0.xyzw, r0.xyzw, r2.xyzw
xor o2.xyzw, r0.xyzw, r3.xyzw
mov r0.xyzw, icb[1].wzyx
xor r0.xyzw, r0.xyzw, icb[3].xyzw
xor r0.xyzw, r0.xyzw, icb[4095].xyzw
and r1.xy, v1.xyxx, l(3, 7, 0, 0)
xor r0.xyzw, r0.xyzw, icb[r1.x + 0].xyzw
xor r0.xyzw, r0.xyzw, icb[r1.y + 1].wxyz
mov o3.xyzw, r0.xyzw
mov r1.z, l(-1)
mov o0.xyzw, icb[r1.z + 0].xyzw
and r1.w, v1.z, l(1)
mul o1.xyzw, v0.xyzw, icb[r1.w + 2].xyxy
ret

// the longest table Direct3D 11 takes, 4,096 rows, read at both ends, across it and past it
cs_5_0
dcl_immediateConstantBuffer rows(4096)
dcl_uav_structured u0, 16
dcl_input vThreadIDInGroupFlattened
dcl_temps 2
dcl_thread_group 16, 1, 1
imul null, r0.x, vThreadIDInGroupFlattened, l(293)
mov r1.xyzw, icb[r0.x + 0].xyzw
xor r1.xyzw, r1.xyzw, icb[0].wzyx
xor r1.xyzw, r1.xyzw, icb[1023].xyzw
xor r1.xyzw, r1.xyzw, icb[1024].xyzw
xor r1.xyzw, r1.xyzw, icb[4095].yzwx
xor r1.xyzw, r1.xyzw, icb[4096].xyzw
store_structured u0.xyzw, vThreadIDInGroupFlattened, l(0), r1.xyzw
ret

// a table just longer than one array's constructor takes
cs_5_0
dcl_immediateConstantBuffer rows(2048)
dcl_uav_structured u0, 16
dcl_input vThreadIDInGroupFlattened
dcl_temps 1
dcl_thread_group 16, 1, 1
imul null, r0.x, vThreadIDInGroupFlattened, l(146)
mov r0.xyzw, icb[r0.x + 0].xyzw
xor r0.xyzw, r0.xyzw, icb[2047].xyzw
store_structured u0.xyzw, vThreadIDInGroupFlattened, l(0), r0.xyzw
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

// a group sync inside control flow: what a shader's light list does. In an if and an if in it, on what an atomic
// counted; in a loop left by breakc whose continue comes before the sync; in a switch
cs_5_0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_uav_structured u0, 16
dcl_uav_typed_texture2d (float,float,float,float) u1
dcl_input vThreadIDInGroupFlattened
dcl_input vThreadGroupID.xy
dcl_input vThreadID.xy
dcl_temps 5
dcl_tgsm_raw g0, 16
dcl_tgsm_structured g1, 8, 32
dcl_thread_group 8, 4, 1
if_z vThreadIDInGroupFlattened
store_raw g0.xy, l(0), l(0, 0, 0, 0)
endif
sync_g_t
and r0.x, vThreadID.x, l(1)
atomic_iadd g0, l(0), r0.x
atomic_umax g0, l(4), vThreadIDInGroupFlattened
sync_g_t
ld_raw r0.yz, l(0), g0.xxyx
mov r4.xyzw, l(0, 0, 0, 0)
uge r1.x, r0.y, l(3)
if_nz r1.x
iadd r1.y, r0.z, vThreadIDInGroupFlattened
store_structured g1.xy, vThreadIDInGroupFlattened, l(0), r1.yxyy
sync_g_t
ieq r1.z, r0.z, l(31)
if_nz r1.z
xor r1.w, vThreadIDInGroupFlattened, l(5)
ld_structured r2.xy, r1.w, l(0), g1.xyxx
sync_g_t
store_structured g1.x, vThreadIDInGroupFlattened, l(4), r2.x
sync_g_t
ld_structured r4.xy, r1.w, l(0), g1.xyxx
else
mov r4.x, l(77)
endif
endif
mov r3.x, l(0)
loop
uge r3.y, r3.x, l(4)
breakc_nz r3.y
iadd r3.x, r3.x, l(1)
ieq r3.z, r3.x, l(2)
if_nz r3.z
iadd r4.z, r4.z, l(100)
continue
endif
if_nz r0.x
iadd r4.w, r4.w, r3.x
endif
atomic_iadd g0, l(8), r3.x
sync_g_t
ld_raw r3.w, l(8), g0.xxxx
sync_g_t
iadd r4.z, r4.z, r3.w
endloop
switch r0.y
case l(16)
sync_g_t
iadd r4.w, r4.w, l(1000)
break
default
mov r4.w, l(3)
break
endswitch
store_structured u0.xyzw, vThreadIDInGroupFlattened, l(0), r4.xyzw
utof r2.xyzw, r4.xyzw
mul r2.xyzw, r2.xyzw, cb0[1].xyzw
store_uav_typed u1.xyzw, vThreadID.xyyy, r2.xyzw
ret

// an early return before a sync, on what the whole group reads; a return for one thread after the last one
cs_5_0
dcl_constantbuffer cb0[1], immediateIndexed
dcl_uav_raw u0
dcl_resource_structured t0, 8
dcl_input vThreadIDInGroupFlattened
dcl_input vThreadGroupID.xy
dcl_temps 3
dcl_tgsm_structured g0, 4, 16
dcl_thread_group 16, 1, 1
ld_structured r0.xy, vThreadGroupID.x, l(0), t0.xyxx
ishl r2.x, vThreadIDInGroupFlattened, l(2)
store_raw u0.x, r2.x, l(1)
ieq r0.z, vThreadGroupID.y, l(1)
if_nz r0.z
retc_nz vThreadGroupID.x
endif
store_structured g0.x, vThreadIDInGroupFlattened, l(0), r2.x
sync_g_t
xor r1.x, vThreadIDInGroupFlattened, l(15)
ld_structured r1.y, r1.x, l(0), g0.xxxx
store_raw u0.x, r2.x, r1.y
sync_uglobal_g_t
ult r1.z, r1.y, l(8)
retc_nz r1.z
iadd r1.y, r1.y, r0.x
store_raw u0.x, r2.x, r1.y
ret

// a group of one that returns before its sync (its first thread's condition is the group's)
cs_5_0
dcl_uav_raw u0
dcl_input vThreadID.xyz
dcl_temps 1
dcl_thread_group 1, 1, 1
store_raw u0.xyz, l(0), vThreadID.xyzx
ieq r0.x, vThreadID.x, vThreadID.x
if_nz r0.x
store_raw u0.x, l(16), l(5)
ret
endif
sync_ugroup_t
store_raw u0.x, l(20), l(6)
ret

// memory barriers without a group sync, in varying flow (WGSL has none there) and out of it
cs_5_0
dcl_uav_raw u0
dcl_input vThreadIDInGroupFlattened
dcl_temps 2
dcl_tgsm_raw g0, 32
dcl_thread_group 8, 1, 1
ishl r0.x, vThreadIDInGroupFlattened, l(2)
store_raw g0.x, r0.x, vThreadIDInGroupFlattened
sync_uglobal
and r0.y, vThreadIDInGroupFlattened, l(1)
if_nz r0.y
atomic_iadd u0, l(64), r0.x
sync_uglobal_g
sync_g
store_raw u0.x, r0.x, l(3)
endif
sync_g_t
ld_raw r1.x, l(12), g0.xxxx
atomic_iadd u0, r0.x, r1.x
ret

ps_5_0
in  v0.xyzw SV_Position 0
out o0.xyzw SV_Target 0
dcl_uav_raw u1
dcl_input_ps_siv linear noperspective v0.xyzw, position
dcl_output o0.xyzw
dcl_temps 1
ftou r0.x, v0.x
store_raw u1.x, l(8), r0.x
sync_uglobal
add o0.xyzw, v0.xyxy, l(1.0, 2.0, 3.0, 4.0)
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

// gather4: a component of the four texels, with offsets in the instruction, constant and not (six bits of each count),
// and compared
ps_5_0
in  v0.xyzw TEXCOORD 0
out o0.xyzw SV_Target 0
out o1.xyzw SV_Target 1
out o2.xyzw SV_Target 2
out o3.xyzw SV_Target 3
dcl_constantbuffer cb0[2], immediateIndexed
dcl_sampler s0, mode_default
dcl_sampler s1, mode_comparison
dcl_sampler s2, mode_default
dcl_resource_texture2d (float,float,float,float) t0
dcl_resource_texture2d (float,float,float,float) t1
dcl_resource_texture2darray (uint,uint,uint,uint) t2
dcl_input_ps linear v0.xyzw
dcl_output o0.xyzw
dcl_output o1.xyzw
dcl_output o2.xyzw
dcl_output o3.xyzw
dcl_temps 4
gather4 r0.xyzw, v0.xyxx, t0.xyzw, s0.x
gather4_aoffimmi(-3,2,0) r1.xyzw, v0.zwzz, t0.wzyx, s0.w
add o0.xyzw, r0.xyzw, r1.xyzw
gather4_po r0.xyzw, v0.xyxx, l(-3, 5, 0, 0), t0.xyzw, s0.y
gather4_po r1.xyzw, v0.zwzz, l(12, -20, 0, 0), t0.yxwz, s2.z
add o1.xyzw, r0.xyzw, r1.xyzw
ftoi r2.xy, v0.zwzz
iadd r2.xy, r2.xyxx, l(94, -7, 0, 0)
gather4_po r0.xyzw, v0.xyxx, r2.xyxx, t0.xyzw, s2.x
gather4_po r3.xyzw, v0.yxyy, cb0[1].xyxx, t0.xyzw, s2.y
add o2.xyzw, r0.xyzw, r3.xyzw
gather4_c r0.xyzw, v0.xyxx, t1.xyzw, s1.x, v0.z
gather4_po_c r1.xyzw, v0.zwzz, r2.yxyy, t1.xyzw, s1.x, l(0.5)
gather4 r3.xyzw, v0.xyzx, t2.xyzw, s0.z
utof r3.xyzw, r3.xyzw
mad r0.xyzw, r1.xyzw, l(2.0, 2.0, 2.0, 2.0), r0.xyzw
add o3.xyzw, r0.xyzw, r3.xyzw
ret

// the sizes of unordered access views (which have one level), and what a multisampled texture says of its samples
cs_5_0
dcl_uav_typed_texture1d (float,float,float,float) u0
dcl_uav_typed_texture2d (float,float,float,float) u1
dcl_uav_typed_texture2darray (uint,uint,uint,uint) u2
dcl_uav_typed_texture3d (float,float,float,float) u3
dcl_uav_typed_texture3d (uint,uint,uint,uint) u4
dcl_uav_structured u5, 16
dcl_resource_texture2dms (float,float,float,float) t0
dcl_resource_texture2d (float,float,float,float) t1
dcl_input vThreadIDInGroupFlattened
dcl_temps 3
dcl_thread_group 8, 1, 1
ushr r0.x, vThreadIDInGroupFlattened, l(2)
ishl r0.y, vThreadIDInGroupFlattened, l(4)
resinfo_uint r1.xyzw, r0.x, u0.xyzw
store_structured u5.xyzw, r0.y, l(0), r1.xyzw
iadd r0.y, r0.y, l(1)
resinfo_uint r1.xyzw, r0.x, u1.wzyx
store_structured u5.xyzw, r0.y, l(0), r1.xyzw
iadd r0.y, r0.y, l(1)
resinfo r1.xyzw, r0.x, u2.xyzw
store_structured u5.xyzw, r0.y, l(0), r1.xyzw
iadd r0.y, r0.y, l(1)
resinfo_rcpFloat r1.xyzw, l(0), u3.xyzw
store_structured u5.xyzw, r0.y, l(0), r1.xyzw
iadd r0.y, r0.y, l(1)
resinfo_uint r1.xyzw, r0.x, u4.xyzw
store_structured u5.xyzw, r0.y, l(0), r1.xyzw
iadd r0.y, r0.y, l(1)
sample_pos r1.xyzw, t0.yxzw, vThreadIDInGroupFlattened
store_structured u5.xyzw, r0.y, l(0), r1.xyzw
iadd r0.y, r0.y, l(1)
sample_info r1.xyzw, t0.xyzw
store_structured u5.xyzw, r0.y, l(0), r1.xyzw
iadd r0.y, r0.y, l(1)
sample_info_uint r1.xyzw, t0.yxxz
store_structured u5.xyzw, r0.y, l(0), r1.xyzw
iadd r0.y, r0.y, l(1)
resinfo_uint r1.xyzw, l(0), t1.xyzw
store_structured u5.xyzw, r0.y, l(0), r1.xyzw
atomic_iadd u4, l(0, 0, 0, 0), l(1)
ret

// a vertex shader that gives no position, as one before a geometry shader may
vs_4_0
in  v0.xyzw POSITION 0
out o0.xyzw TEXCOORD 0
dcl_input v0.xyzw
dcl_output o0.xyzw
mul o0.xyzw, v0.xyzw, l(2.0, 3.0, 4.0, 5.0)
ret

// 11 storage buffers: t3, of the largest elements, is read as a uniform buffer; t4's size is asked for, so it is not
cs_5_0
dcl_resource_structured t0, 4
dcl_resource_structured t1, 8
dcl_resource_structured t2, 24
dcl_resource_structured t3, 72
dcl_resource_structured t4, 80
dcl_resource_structured t5, 4
dcl_resource_structured t6, 4
dcl_resource_structured t7, 4
dcl_resource_raw t8
dcl_resource_raw t9
dcl_uav_structured u0, 16
dcl_input vThreadIDInGroupFlattened
dcl_temps 3
dcl_thread_group 16, 1, 1
and r0.x, vThreadIDInGroupFlattened, l(7)
ishl r0.y, r0.x, l(2)
iadd r0.z, r0.y, l(40)
ishl r0.w, vThreadIDInGroupFlattened, l(2)
ld_structured r1.xyzw, r0.w, l(56), t3.wzyx
store_structured u0.xyzw, r0.w, l(0), r1.xyzw
iadd r0.w, r0.w, l(1)
ld_structured r1.xyzw, r0.x, r0.z, t3.xyzw
ld_structured r2.x, r0.x, l(0), t0.xxxx
xor r1.x, r1.x, r2.x
ld_structured r2.xy, r0.x, l(0), t1.xyxx
xor r1.xy, r1.xyxx, r2.xyxx
ld_structured r2.xyzw, r0.x, l(8), t2.xyzw
xor r1.xyzw, r1.xyzw, r2.xyzw
store_structured u0.xyzw, r0.w, l(0), r1.xyzw
iadd r0.w, r0.w, l(1)
ld_structured r1.xyzw, r0.x, l(64), t4.xyzw
ld_structured r2.x, r0.x, l(0), t5.xxxx
ld_structured r2.y, r0.x, l(0), t6.xxxx
ld_structured r2.z, r0.x, l(0), t7.xxxx
ld_raw r2.w, r0.y, t8.xxxx
xor r1.xyzw, r1.xyzw, r2.xyzw
ld_raw r2.xyzw, r0.y, t9.xyzw
xor r1.xyzw, r1.xyzw, r2.xyzw
bufinfo r2.x, t4.xxxx
iadd r1.x, r1.x, r2.x
store_structured u0.xyzw, r0.w, l(0), r1.xyzw
ret

// two typed buffers, read inside of them and past their end (where their views begin is a uniform of the translation)
ps_5_0
in  v0.xyzw SV_Position 0
out o0.xyzw SV_Target 0
dcl_resource_buffer (float,float,float,float) t0
dcl_resource_buffer (float,float,float,float) t1
dcl_input_ps_siv linear noperspective v0.xyzw, position
dcl_output o0.xyzw
dcl_temps 3
ftou r0.xy, v0.xyxx
ld r1.xyzw, r0.xxxx, t0.xyzw
ishl r0.y, r0.y, l(4)
ld r2.xyzw, r0.yyyy, t1.wzyx
add o0.xyzw, r1.xyzw, r2.xyzw
ret
