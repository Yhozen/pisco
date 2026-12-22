// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-points/points.asm: points.c's shaders, in the assembly of tools/dxbc-wgsl/dxbc-asm.mjs. Each stage has a
// cb0 of its own, with other values.

// the vertex shader: a point's place in pixels (its row: twice the instance's number) to clip space, and both numbers and
// the point's tag passed on
vs_4_0
in  v0.x PLACE 0
in  v1.x TAG 0
in  v2.x SV_VertexID 0
in  v3.x SV_InstanceID 0
out o0.xyzw SV_Position 0
out o1.xyz  TEXCOORD 0
dcl_constantbuffer cb0[1], immediateIndexed
dcl_input v0.x
dcl_input v1.x
dcl_input_sgv v2.x, vertex_id
dcl_input_sgv v3.x, instance_id
dcl_output_siv o0.xyzw, position
dcl_output o1.xyz
dcl_temps 1
utof r0.x, v2.x
utof r0.y, v3.x
mov o1.xy, r0.xyxx
mov o1.z, v1.x
add r0.z, v0.x, l(0.5)
mad r0.w, r0.y, l(2.0), l(0.5)
mad o0.xy, r0.zwzz, cb0[0].xyxx, cb0[0].zwzz
mov o0.zw, l(0.0, 0.0, 0.5, 1.0)
ret

// quad: 2 x 2 pixels from the point's pixel on, 4 vertices, the first two of them one emit in a loop of two turns
gs_4_0
in  v0.xyzw SV_Position 0
in  v1.xyz  TEXCOORD 0
out o0.xyzw SV_Position 0
out o1.xyz  TEXCOORD 0
dcl_constantbuffer cb0[1], immediateIndexed
dcl_input_siv v[1][0].xyzw, position
dcl_input v[1][1].xyz
dcl_temps 3
dcl_inputprimitive point
dcl_outputtopology trianglestrip
dcl_output_siv o0.xyzw, position
dcl_output o1.xyz
dcl_maxout 4
mad r0.xy, cb0[0].xyxx, l(-0.5, -0.5, 0.0, 0.0), v[0][0].xyxx
mov r1.x, l(0)
loop
  ige r1.y, r1.x, l(2)
  breakc_nz r1.y
  itof r1.z, r1.x
  mul r1.z, r1.z, l(2.0)
  mad o0.x, r1.z, cb0[0].x, r0.x
  mov o0.y, r0.y
  mov o0.zw, v[0][0].zzzw
  mov o1.xyz, v[0][1].xyzx
  emit
  iadd r1.x, r1.x, l(1)
endloop
mad r0.z, cb0[0].y, l(2.0), r0.y
mov o0.x, r0.x
mov o0.y, r0.z
  mov o0.zw, v[0][0].zzzw
  mov o1.xyz, v[0][1].xyzx
emit
mad o0.x, cb0[0].x, l(2.0), r0.x
mov o0.y, r0.z
  mov o0.zw, v[0][0].zzzw
  mov o1.xyz, v[0][1].xyzx
emit
ret

// sparse: the same, but a point whose texel of t0 is dark returns before its first emit
gs_4_0
in  v0.xyzw SV_Position 0
in  v1.xyz  TEXCOORD 0
out o0.xyzw SV_Position 0
out o1.xyz  TEXCOORD 0
dcl_constantbuffer cb0[1], immediateIndexed
dcl_sampler s0, mode_default
dcl_resource_texture2d (float,float,float,float) t0
dcl_input_siv v[1][0].xyzw, position
dcl_input v[1][1].xyz
dcl_temps 3
dcl_inputprimitive point
dcl_outputtopology trianglestrip
dcl_output_siv o0.xyzw, position
dcl_output o1.xyz
dcl_maxout 4
mad r0.xy, cb0[0].xyxx, l(-0.5, -0.5, 0.0, 0.0), v[0][0].xyxx
add r2.x, v[0][1].z, l(-99.5)
mul r2.x, r2.x, l(0.0625)
mov r2.y, l(0.5)
sample_l r2.xyzw, r2.xyxx, t0.xyzw, s0, l(0.0)
lt r2.x, r2.x, l(0.5)
if_nz r2.x
  ret
endif
mov r1.x, l(0)
loop
  ige r1.y, r1.x, l(2)
  breakc_nz r1.y
  itof r1.z, r1.x
  mul r1.z, r1.z, l(2.0)
  mad o0.x, r1.z, cb0[0].x, r0.x
  mov o0.y, r0.y
  mov o0.zw, v[0][0].zzzw
  mov o1.xyz, v[0][1].xyzx
  emit
  iadd r1.x, r1.x, l(1)
endloop
mad r0.z, cb0[0].y, l(2.0), r0.y
mov o0.x, r0.x
mov o0.y, r0.z
  mov o0.zw, v[0][0].zzzw
  mov o1.xyz, v[0][1].xyzx
emit
mad o0.x, cb0[0].x, l(2.0), r0.x
mov o0.y, r0.z
  mov o0.zw, v[0][0].zzzw
  mov o1.xyz, v[0][1].xyzx
emit
ret

// some: 2, 4 or 6 vertices, by the point's number: nothing, a pixel's width, two; and a cut at the end
gs_4_0
in  v0.xyzw SV_Position 0
in  v1.xyz  TEXCOORD 0
out o0.xyzw SV_Position 0
out o1.xyz  TEXCOORD 0
dcl_constantbuffer cb0[1], immediateIndexed
dcl_input_siv v[1][0].xyzw, position
dcl_input v[1][1].xyz
dcl_temps 3
dcl_inputprimitive point
dcl_outputtopology trianglestrip
dcl_output_siv o0.xyzw, position
dcl_output o1.xyz
dcl_maxout 6
mad r0.xy, cb0[0].xyxx, l(-0.5, -0.5, 0.0, 0.0), v[0][0].xyxx
ftou r2.x, v[0][1].x
udiv null, r2.x, r2.x, l(3)
iadd r2.x, r2.x, l(1)
mad r0.z, cb0[0].y, l(2.0), r0.y
mov r1.x, l(0)
loop
  ige r1.y, r1.x, r2.x
  breakc_nz r1.y
  itof r1.z, r1.x
  mad r1.w, r1.z, cb0[0].x, r0.x
  mov o0.x, r1.w
  mov o0.y, r0.z
  mov o0.zw, v[0][0].zzzw
  mov o1.xyz, v[0][1].xyzx
  emit
  mov o0.x, r1.w
  mov o0.y, r0.y
  mov o0.zw, v[0][0].zzzw
  mov o1.xyz, v[0][1].xyzx
  emit
  iadd r1.x, r1.x, l(1)
endloop
cut
ret

// long: 18 vertices, 8 pixels, and a second output that goes from 0 to 8 along them
gs_4_0
in  v0.xyzw SV_Position 0
in  v1.xyz  TEXCOORD 0
out o0.xyzw SV_Position 0
out o1.xyz  TEXCOORD 0
out o2.xy   TEXCOORD 3
dcl_constantbuffer cb0[1], immediateIndexed
dcl_input_siv v[1][0].xyzw, position
dcl_input v[1][1].xyz
dcl_temps 3
dcl_inputprimitive point
dcl_outputtopology trianglestrip
dcl_output_siv o0.xyzw, position
dcl_output o1.xyz
dcl_output o2.xy
dcl_maxout 18
mad r0.xy, cb0[0].xyxx, l(-0.5, -0.5, 0.0, 0.0), v[0][0].xyxx
mad r0.z, cb0[0].y, l(2.0), r0.y
mov r1.x, l(0)
loop
  ige r1.y, r1.x, l(9)
  breakc_nz r1.y
  itof r1.z, r1.x
  mad r1.w, r1.z, cb0[0].x, r0.x
  mov o0.x, r1.w
  mov o0.y, r0.z
  mov o0.zw, v[0][0].zzzw
  mov o1.xyz, v[0][1].xyzx
  mov o2.x, r1.z
  mov o2.y, v[0][1].z
  emit
  mov o0.x, r1.w
  mov o0.y, r0.y
  mov o0.zw, v[0][0].zzzw
  mov o1.xyz, v[0][1].xyzx
  mov o2.x, r1.z
  mov o2.y, v[0][1].z
  emit
  iadd r1.x, r1.x, l(1)
endloop
ret

// five: shader model 5's emit and cut of a stream; one pixel's width
gs_5_0
in  v0.xyzw SV_Position 0
in  v1.xyz  TEXCOORD 0
out o0.xyzw SV_Position 0
out o1.xyz  TEXCOORD 0
dcl_constantbuffer cb0[1], immediateIndexed
dcl_input_siv v[1][0].xyzw, position
dcl_input v[1][1].xyz
dcl_temps 3
dcl_inputprimitive point
dcl_stream m0
dcl_outputtopology trianglestrip
dcl_output_siv o0.xyzw, position
dcl_output o1.xyz
dcl_maxout 4
mad r0.xy, cb0[0].xyxx, l(-0.5, -0.5, 0.0, 0.0), v[0][0].xyxx
mad r0.z, cb0[0].y, l(2.0), r0.y
mov r1.x, l(0)
loop
  ige r1.y, r1.x, l(2)
  breakc_nz r1.y
  itof r1.z, r1.x
  mad r1.w, r1.z, cb0[0].x, r0.x
  mov o0.x, r1.w
  mov o0.y, r0.z
  mov o0.zw, v[0][0].zzzw
  mov o1.xyz, v[0][1].xyzx
  emit_stream m0
  mov o0.x, r1.w
  mov o0.y, r0.y
  mov o0.zw, v[0][0].zzzw
  mov o1.xyz, v[0][1].xyzx
  emit_stream m0
  iadd r1.x, r1.x, l(1)
endloop
cut_stream m0
ret

// twice: two strips of a point, which is not drawn
gs_4_0
in  v0.xyzw SV_Position 0
in  v1.xyz  TEXCOORD 0
out o0.xyzw SV_Position 0
out o1.xyz  TEXCOORD 0
dcl_constantbuffer cb0[1], immediateIndexed
dcl_input_siv v[1][0].xyzw, position
dcl_input v[1][1].xyz
dcl_temps 3
dcl_inputprimitive point
dcl_outputtopology trianglestrip
dcl_output_siv o0.xyzw, position
dcl_output o1.xyz
dcl_maxout 8
mad r0.xy, cb0[0].xyxx, l(-0.5, -0.5, 0.0, 0.0), v[0][0].xyxx
mov r1.x, l(0)
loop
  ige r1.y, r1.x, l(2)
  breakc_nz r1.y
  itof r1.z, r1.x
  mul r1.z, r1.z, l(2.0)
  mad o0.x, r1.z, cb0[0].x, r0.x
  mov o0.y, r0.y
  mov o0.zw, v[0][0].zzzw
  mov o1.xyz, v[0][1].xyzx
  emit
  iadd r1.x, r1.x, l(1)
endloop
mad r0.z, cb0[0].y, l(2.0), r0.y
mov o0.x, r0.x
mov o0.y, r0.z
  mov o0.zw, v[0][0].zzzw
  mov o1.xyz, v[0][1].xyzx
emit
mad o0.x, cb0[0].x, l(2.0), r0.x
mov o0.y, r0.z
  mov o0.zw, v[0][0].zzzw
  mov o1.xyz, v[0][1].xyzx
emit
cut
mov r1.x, l(0)
loop
  ige r1.y, r1.x, l(2)
  breakc_nz r1.y
  itof r1.z, r1.x
  mul r1.z, r1.z, l(2.0)
  mad o0.x, r1.z, cb0[0].x, r0.x
  mov o0.y, r0.y
  mov o0.zw, v[0][0].zzzw
  mov o1.xyz, v[0][1].xyzx
  emit
  iadd r1.x, r1.x, l(1)
endloop
mad r0.z, cb0[0].y, l(2.0), r0.y
mov o0.x, r0.x
mov o0.y, r0.z
  mov o0.zw, v[0][0].zzzw
  mov o1.xyz, v[0][1].xyzx
emit
mad o0.x, cb0[0].x, l(2.0), r0.x
mov o0.y, r0.z
  mov o0.zw, v[0][0].zzzw
  mov o1.xyz, v[0][1].xyzx
emit
ret

// the pixel shader: what the geometry shader gave, and its own cb0
ps_4_0
in  v0.xyzw SV_Position 0
in  v1.xyz  TEXCOORD 0
out o0.xyzw SV_Target 0
dcl_constantbuffer cb0[1], immediateIndexed
dcl_input_ps linear v1.xyz
dcl_output o0.xyzw
mov o0.xyz, v1.xyzx
mov o0.w, cb0[0].x
ret

// ... with the second output, doubled
ps_4_0
in  v0.xyzw SV_Position 0
in  v1.xyz  TEXCOORD 0
in  v2.xy   TEXCOORD 3
out o0.xyzw SV_Target 0
dcl_input_ps linear v1.xyz
dcl_input_ps linear v2.xy
dcl_output o0.xyzw
mov o0.xyz, v1.xyzx
add o0.w, v2.x, v2.x
ret
