// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-layers/layers.asm: layers.c's shaders, in the assembly of tools/dxbc-wgsl/dxbc-asm.mjs.

// the vertex shader: a rectangle of the target's height from its left edge, wider with each instance, its corners by the
// vertex's number (cb0[1].xy: a bit a vertex); the layer is the instance's number and cb0[0].x
vs_5_0
in  v0.x SV_VertexID 0
in  v1.x SV_InstanceID 0
out o0.xyzw SV_Position 0
out o1.xy   TEXCOORD 0
out o2.x    SV_RenderTargetArrayIndex 0 uint
dcl_constantbuffer cb0[2], immediateIndexed
dcl_input_sgv v0.x, vertex_id
dcl_input_sgv v1.x, instance_id
dcl_output_siv o0.xyzw, position
dcl_output o1.xy
dcl_output_siv o2.x, rendertarget_array_index
dcl_temps 2
ushr r0.xy, cb0[1].xyxx, v0.xxxx
and r0.xy, r0.xyxx, l(1, 1, 1, 1)
utof r0.xy, r0.xyxx
utof r1.x, v1.x
add r0.z, r1.x, cb0[1].z
mul r0.z, r0.z, cb0[1].w
mad o0.x, r0.x, r0.z, l(-1.0)
mad o0.y, r0.y, l(-2.0), l(1.0)
mad o0.z, r1.x, cb0[0].w, cb0[0].z
mov o0.w, l(1.0)
add o1.x, r1.x, cb0[0].y
mov o1.y, l(0.5)
iadd o2.x, v1.x, cb0[0].x
ret

// ... which gives the layer to a geometry shader
vs_5_0
in  v0.x SV_VertexID 0
in  v1.x SV_InstanceID 0
out o0.xyzw SV_Position 0
out o1.xy   TEXCOORD 0
out o2.x    TEXCOORD 1 uint
dcl_constantbuffer cb0[2], immediateIndexed
dcl_input_sgv v0.x, vertex_id
dcl_input_sgv v1.x, instance_id
dcl_output_siv o0.xyzw, position
dcl_output o1.xy
dcl_output o2.x
dcl_temps 2
ushr r0.xy, cb0[1].xyxx, v0.xxxx
and r0.xy, r0.xyxx, l(1, 1, 1, 1)
utof r0.xy, r0.xyxx
utof r1.x, v1.x
add r0.z, r1.x, cb0[1].z
mul r0.z, r0.z, cb0[1].w
mad o0.x, r0.x, r0.z, l(-1.0)
mad o0.y, r0.y, l(-2.0), l(1.0)
mad o0.z, r1.x, cb0[0].w, cb0[0].z
mov o0.w, l(1.0)
add o1.x, r1.x, cb0[0].y
mov o1.y, l(0.5)
iadd o2.x, v1.x, cb0[0].x
ret

// from vertex buffers: a corner, and by instance the layer and the value
vs_4_0
in  v0.xy CORNER 0
in  v1.x  LAYER 0 uint
in  v2.x  VALUE 0
out o0.xyzw SV_Position 0
out o1.xy   TEXCOORD 0
out o2.x    SV_RenderTargetArrayIndex 0 uint
dcl_input v0.xy
dcl_input v1.x
dcl_input v2.x
dcl_output_siv o0.xyzw, position
dcl_output o1.xy
dcl_output_siv o2.x, rendertarget_array_index
mov o0.xy, v0.xyxx
mov o0.zw, l(0.0, 0.0, 0.5, 1.0)
mov o1.x, v2.x
mov o1.y, l(0.5)
mov o2.x, v1.x
ret

// a geometry shader that passes a triangle on
gs_5_0
in  v0.xyzw SV_Position 0
in  v1.xy   TEXCOORD 0
in  v2.x    TEXCOORD 1 uint
out o0.xyzw SV_Position 0
out o1.xy   TEXCOORD 0
out o2.x    SV_RenderTargetArrayIndex 0 uint
dcl_input_siv v[3][0].xyzw, position
dcl_input v[3][1].xy
dcl_input v[3][2].x
dcl_temps 1
dcl_inputprimitive triangle
dcl_stream m0
dcl_outputtopology trianglestrip
dcl_output_siv o0.xyzw, position
dcl_output o1.xy
dcl_output_siv o2.x, rendertarget_array_index
dcl_maxout 3
mov o0.xyzw, v[0][0].xyzw
mov o1.xy, v[0][1].xyxx
mov o2.x, v[0][2].x
emit_stream m0
mov o0.xyzw, v[1][0].xyzw
mov o1.xy, v[1][1].xyxx
mov o2.x, v[1][2].x
emit_stream m0
mov o0.xyzw, v[2][0].xyzw
mov o1.xy, v[2][1].xyxx
mov o2.x, v[2][2].x
emit_stream m0
ret

// the same by way of a temporary, the layer always the first vertex's, and a cut at the end
gs_4_0
in  v0.xyzw SV_Position 0
in  v1.xy   TEXCOORD 0
in  v2.x    TEXCOORD 1 uint
out o0.xyzw SV_Position 0
out o1.xy   TEXCOORD 0
out o2.x    SV_RenderTargetArrayIndex 0 uint
dcl_input_siv v[3][0].xyzw, position
dcl_input v[3][1].xy
dcl_input v[3][2].x
dcl_temps 1
dcl_inputprimitive triangle
dcl_outputtopology trianglestrip
dcl_output_siv o0.xyzw, position
dcl_output o1.xy
dcl_output_siv o2.x, rendertarget_array_index
dcl_maxout 3
mov r0.x, v[0][2].x
mov o0.xyzw, v[0][0].xyzw
mov o1.xy, v[0][1].xyxx
mov o2.x, r0.x
emit
mov o0.xyzw, v[1][0].xyzw
mov o1.xy, v[1][1].xyxx
mov o2.x, r0.x
emit
mov o0.xyzw, v[2][0].xyzw
mov o1.xy, v[2][1].xyxx
mov o2.x, r0.x
emit
cut
ret

// one that works the layer out: not drawn
gs_4_0
in  v0.xyzw SV_Position 0
in  v1.xy   TEXCOORD 0
in  v2.x    TEXCOORD 1 uint
out o0.xyzw SV_Position 0
out o1.xy   TEXCOORD 0
out o2.x    SV_RenderTargetArrayIndex 0 uint
dcl_input_siv v[3][0].xyzw, position
dcl_input v[3][1].xy
dcl_input v[3][2].x
dcl_temps 1
dcl_inputprimitive triangle
dcl_outputtopology trianglestrip
dcl_output_siv o0.xyzw, position
dcl_output o1.xy
dcl_output_siv o2.x, rendertarget_array_index
dcl_maxout 3
iadd r0.x, v[0][2].x, l(1)
mov o0.xyzw, v[0][0].xyzw
mov o1.xy, v[0][1].xyxx
mov o2.x, r0.x
emit
mov o0.xyzw, v[1][0].xyzw
mov o1.xy, v[1][1].xyxx
mov o2.x, r0.x
emit
mov o0.xyzw, v[2][0].xyzw
mov o1.xy, v[2][1].xyxx
mov o2.x, r0.x
emit
ret

// one that turns the triangle round: not drawn
gs_4_0
in  v0.xyzw SV_Position 0
in  v1.xy   TEXCOORD 0
in  v2.x    TEXCOORD 1 uint
out o0.xyzw SV_Position 0
out o1.xy   TEXCOORD 0
out o2.x    SV_RenderTargetArrayIndex 0 uint
dcl_input_siv v[3][0].xyzw, position
dcl_input v[3][1].xy
dcl_input v[3][2].x
dcl_temps 1
dcl_inputprimitive triangle
dcl_outputtopology trianglestrip
dcl_output_siv o0.xyzw, position
dcl_output o1.xy
dcl_output_siv o2.x, rendertarget_array_index
dcl_maxout 3
mov o0.xyzw, v[0][0].xyzw
mov o1.xy, v[0][1].xyxx
mov o2.x, v[0][2].x
emit
mov o0.xyzw, v[2][0].xyzw
mov o1.xy, v[2][1].xyxx
mov o2.x, v[0][2].x
emit
mov o0.xyzw, v[1][0].xyzw
mov o1.xy, v[1][1].xyxx
mov o2.x, v[0][2].x
emit
ret

// the pixel shader: the value, and the layer as it reads it
ps_4_0
in  v0.xyzw SV_Position 0
in  v1.xy   TEXCOORD 0
in  v2.x    SV_RenderTargetArrayIndex 0 uint
out o0.xyzw SV_Target 0
dcl_input_ps linear v1.xy
dcl_input_ps_siv constant v2.x, rendertarget_array_index
dcl_output o0.xyzw
mov o0.x, v1.x
utof o0.y, v2.x
mov o0.zw, l(0.0, 0.0, 0.0, 1.0)
ret

// ... into two targets, the second's value 4 more
ps_4_0
in  v0.xyzw SV_Position 0
in  v1.xy   TEXCOORD 0
in  v2.x    SV_RenderTargetArrayIndex 0 uint
out o0.xyzw SV_Target 0
out o1.xyzw SV_Target 1
dcl_input_ps linear v1.xy
dcl_input_ps_siv constant v2.x, rendertarget_array_index
dcl_output o0.xyzw
dcl_output o1.xyzw
dcl_temps 1
utof r0.y, v2.x
mov o0.x, v1.x
mov o0.y, r0.y
mov o0.zw, l(0.0, 0.0, 0.0, 1.0)
add o1.x, v1.x, l(4.0)
mov o1.y, r0.y
mov o1.zw, l(0.0, 0.0, 0.0, 1.0)
ret

// ... tested against the depth before it, and counting its pixels
ps_5_0
in  v0.xyzw SV_Position 0
in  v1.xy   TEXCOORD 0
in  v2.x    SV_RenderTargetArrayIndex 0 uint
out o0.xyzw SV_Target 0
dcl_globalflags forceearlydepthstencil
dcl_uav_raw u1
dcl_input_ps linear v1.xy
dcl_input_ps_siv constant v2.x, rendertarget_array_index
dcl_output o0.xyzw
atomic_iadd u1, l(0), l(1)
mov o0.x, v1.x
utof o0.y, v2.x
mov o0.zw, l(0.0, 0.0, 0.0, 1.0)
ret

// a vertex shader that names no layer, and its pixel shader
vs_5_0
in  v0.x SV_VertexID 0
in  v1.x SV_InstanceID 0
out o0.xyzw SV_Position 0
out o1.xy   TEXCOORD 0
dcl_constantbuffer cb0[2], immediateIndexed
dcl_input_sgv v0.x, vertex_id
dcl_input_sgv v1.x, instance_id
dcl_output_siv o0.xyzw, position
dcl_output o1.xy
dcl_temps 2
ushr r0.xy, cb0[1].xyxx, v0.xxxx
and r0.xy, r0.xyxx, l(1, 1, 1, 1)
utof r0.xy, r0.xyxx
utof r1.x, v1.x
add r0.z, r1.x, cb0[1].z
mul r0.z, r0.z, cb0[1].w
mad o0.x, r0.x, r0.z, l(-1.0)
mad o0.y, r0.y, l(-2.0), l(1.0)
mad o0.z, r1.x, cb0[0].w, cb0[0].z
mov o0.w, l(1.0)
add o1.x, r1.x, cb0[0].y
mov o1.y, l(0.5)
ret

ps_4_0
in  v0.xyzw SV_Position 0
in  v1.xy   TEXCOORD 0
out o0.xyzw SV_Target 0
dcl_input_ps linear v1.xy
dcl_output o0.xyzw
mov o0.x, v1.x
mov o0.yzw, l(0.0, 0.0, 0.0, 1.0)
ret
