// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-geometry/geometry.asm: geometry.c's shaders, in the assembly of tools/dxbc-wgsl/dxbc-asm.mjs. Each stage
// has a cb0 of its own, with other values.

// the vertex shader: a place in pixels, moved by the instance's, to clip space; the vertex's value and number; the
// instance's place and number together. (The signature names an input that the code does not read.)
vs_5_0
in  v0.xy   PLACE 0
in  v1.xyzw VALUE 0
in  v2.x    MARK 0 uint
in  v3.xy   SHIFT 0 int
in  v4.xy   UNREAD 0
in  v5.x    SV_VertexID 0
in  v6.x    SV_InstanceID 0
out o0.xyzw SV_Position 0
out o1.xy   TEXCOORD 0
out o2.x    TEXCOORD 1 uint
dcl_constantbuffer cb0[1], immediateIndexed
dcl_input v0.xy
dcl_input v1.x
dcl_input v2.x
dcl_input v3.xy
dcl_input_sgv v5.x, vertex_id
dcl_input_sgv v6.x, instance_id
dcl_output_siv o0.xyzw, position
dcl_output o1.xy
dcl_output o2.x
dcl_temps 1
itof r0.xy, v3.xyxx
add r0.xy, r0.xyxx, v0.xyxx
mad o0.xy, r0.xyxx, cb0[0].xyxx, l(-1.0, 1.0, 0.0, 0.0)
mov o0.zw, l(0.0, 0.0, 0.5, 1.0)
mul r0.x, v1.x, l(255.0)
round_ne o1.x, r0.x
utof o1.y, v5.x
iadd o2.x, v2.x, v6.x
ret

// copies: the triangle into slices 0, 1 and 3, a strip each, the slice beside a number in one register
gs_5_0
in  v0.xyzw SV_Position 0
in  v1.xy   TEXCOORD 0
in  v2.x    TEXCOORD 1 uint
out o0.xyzw SV_Position 0
out o1.xyz  TEXCOORD 0
out o2.x    TEXCOORD 1 uint
out o2.y    SV_RenderTargetArrayIndex 0 uint
dcl_input_siv v[3][0].xyzw, position
dcl_input v[3][1].xy
dcl_input v[3][2].x
dcl_inputprimitive triangle
dcl_stream m0
dcl_outputtopology trianglestrip
dcl_output_siv o0.xyzw, position
dcl_output o1.xyz
dcl_output o2.x
dcl_output_siv o2.y, rendertarget_array_index
dcl_maxout 9
mov o0.xyzw, v[0][0].xyzw
mov o1.xyz, v[0][1].xyxx
mov o2.x, v[0][2].x
mov o2.y, l(0)
emit_stream m0
mov o0.xyzw, v[1][0].xyzw
mov o1.xyz, v[1][1].xyxx
mov o2.x, v[1][2].x
mov o2.y, l(0)
emit_stream m0
mov o0.xyzw, v[2][0].xyzw
mov o1.xyz, v[2][1].xyxx
mov o2.x, v[2][2].x
mov o2.y, l(0)
emit_stream m0
cut_stream m0
mov o0.xyzw, v[0][0].xyzw
mov o1.xyz, v[0][1].xyxx
mov o2.x, v[0][2].x
mov o2.y, l(1)
emit_stream m0
mov o0.xyzw, v[1][0].xyzw
mov o1.xyz, v[1][1].xyxx
mov o2.x, v[1][2].x
mov o2.y, l(1)
emit_stream m0
mov o0.xyzw, v[2][0].xyzw
mov o1.xyz, v[2][1].xyxx
mov o2.x, v[2][2].x
mov o2.y, l(1)
emit_stream m0
cut_stream m0
mov o0.xyzw, v[0][0].xyzw
mov o1.xyz, v[0][1].xyxx
mov o2.x, v[0][2].x
mov o2.y, l(3)
emit_stream m0
mov o0.xyzw, v[1][0].xyzw
mov o1.xyz, v[1][1].xyxx
mov o2.x, v[1][2].x
mov o2.y, l(3)
emit_stream m0
mov o0.xyzw, v[2][0].xyzw
mov o1.xyz, v[2][1].xyxx
mov o2.x, v[2][2].x
mov o2.y, l(3)
emit_then_cut_stream m0
ret

// slices: a loop over the slices from cb0[0].x to cb0[0].y; for each that a buffer (t0) says is on, the triangle moved to
// the right by what it says, its value with what it says added. The layer is another number after the first vertex, which
// Direct3D takes. The number of the primitive is passed on
gs_5_0
in  v0.xyzw SV_Position 0
in  v1.xy   TEXCOORD 0
in  v2.x    TEXCOORD 1 uint
out o0.xyzw SV_Position 0
out o1.xyz  TEXCOORD 0
out o2.x    TEXCOORD 1 uint
out o2.y    SV_RenderTargetArrayIndex 0 uint
dcl_constantbuffer cb0[1], immediateIndexed
dcl_resource_structured t0, 16
dcl_input_siv v[3][0].xyzw, position
dcl_input v[3][1].xy
dcl_input v[3][2].x
dcl_input vPrim
dcl_temps 3
dcl_inputprimitive triangle
dcl_stream m0
dcl_outputtopology trianglestrip
dcl_output_siv o0.xyzw, position
dcl_output o1.xyz
dcl_output o2.x
dcl_output_siv o2.y, rendertarget_array_index
dcl_maxout 12
utof r2.x, vPrim
mov r0.x, cb0[0].x
loop
  ilt r0.y, cb0[0].y, r0.x
  breakc_nz r0.y
  ld_structured r1.xyz, r0.x, l(0), t0.xyzx
  if_nz r1.x
    mul r1.y, r1.y, cb0[0].z
    add o0.x, v[0][0].x, r1.y
    mov o0.yzw, v[0][0].xyzw
    add o1.x, v[0][1].x, r1.z
    mov o1.y, v[0][1].y
    mov o1.z, r2.x
    mov o2.x, v[0][2].x
    mov o2.y, r0.x
    emit_stream m0
    add o0.x, v[1][0].x, r1.y
    mov o0.yzw, v[1][0].xyzw
    add o1.x, v[1][1].x, r1.z
    mov o1.y, v[1][1].y
    mov o1.z, r2.x
    mov o2.x, v[1][2].x
    mov o2.y, l(2)
    emit_stream m0
    add o0.x, v[2][0].x, r1.y
    mov o0.yzw, v[2][0].xyzw
    add o1.x, v[2][1].x, r1.z
    mov o1.y, v[2][1].y
    mov o1.z, r2.x
    mov o2.x, v[2][2].x
    mov o2.y, l(2)
    emit_stream m0
    cut_stream m0
  endif
  iadd r0.x, r0.x, l(1)
endloop
ret

// mixed: strips that differ: at the first vertex a square of 2 pixels, by a loop of four turns, and below it, where the
// value is odd, a triangle of 2 pixels' width; each vertex of the square of a value one more
gs_4_0
in  v0.xyzw SV_Position 0
in  v1.xy   TEXCOORD 0
in  v2.x    TEXCOORD 1 uint
out o0.xyzw SV_Position 0
out o1.xyz  TEXCOORD 0
out o2.x    TEXCOORD 1 uint
dcl_constantbuffer cb0[1], immediateIndexed
dcl_input_siv v[3][0].xyzw, position
dcl_input v[3][1].xy
dcl_input v[3][2].x
dcl_temps 3
dcl_inputprimitive triangle
dcl_outputtopology trianglestrip
dcl_output_siv o0.xyzw, position
dcl_output o1.xyz
dcl_output o2.x
dcl_maxout 7
mov r0.x, l(0)
loop
  uge r0.y, r0.x, l(4)
  breakc_nz r0.y
  and r0.z, r0.x, l(1)
  ushr r0.w, r0.x, l(1)
  utof r1.xy, r0.zwzz
  add r1.xy, r1.xyxx, r1.xyxx
  mad o0.xy, r1.xyxx, cb0[0].zwzz, v[0][0].xyxx
  mov o0.zw, v[0][0].xyzw
  utof r1.z, r0.x
  add o1.x, v[0][1].x, r1.z
  mov o1.yz, v[0][1].xyxx
  mov o2.x, v[0][2].x
  emit
  iadd r0.x, r0.x, l(1)
endloop
cut
ftou r0.x, v[0][1].x
and r0.x, r0.x, l(1)
if_nz r0.x
  mad r2.xy, cb0[0].zwzz, l(0.0, 3.0, 0.0, 0.0), v[0][0].xyxx
  mov o0.xy, r2.xyxx
  mov o0.zw, v[0][0].xyzw
  mov o1.xyz, v[0][1].xyxx
  mov o2.x, v[0][2].x
  emit
  mad o0.xy, cb0[0].zwzz, l(2.5, 0.0, 0.0, 0.0), r2.xyxx
  mov o0.zw, v[0][0].xyzw
  mov o1.xyz, v[1][1].xyxx
  mov o2.x, v[1][2].x
  emit
  mad o0.xy, cb0[0].zwzz, l(0.0, 2.5, 0.0, 0.0), r2.xyxx
  mov o0.zw, v[0][0].xyzw
  mov o1.xyz, v[2][1].xyxx
  mov o2.x, v[2][2].x
  emit
endif
ret

// lines: a row of pixels from a line's first vertex to its second, one strip of four
gs_4_0
in  v0.xyzw SV_Position 0
in  v1.xy   TEXCOORD 0
in  v2.x    TEXCOORD 1 uint
out o0.xyzw SV_Position 0
out o1.xyz  TEXCOORD 0
out o2.x    TEXCOORD 1 uint
dcl_constantbuffer cb0[1], immediateIndexed
dcl_input_siv v[2][0].xyzw, position
dcl_input v[2][1].xy
dcl_input v[2][2].x
dcl_input vPrim
dcl_temps 1
dcl_inputprimitive line
dcl_outputtopology trianglestrip
dcl_output_siv o0.xyzw, position
dcl_output o1.xyz
dcl_output o2.x
dcl_maxout 4
utof r0.x, vPrim
mov o0.xyzw, v[0][0].xyzw
mov o1.xy, v[0][1].xyxx
mov o1.z, r0.x
mov o2.x, v[0][2].x
emit
mov o0.xyzw, v[1][0].xyzw
mov o1.xy, v[0][1].xyxx
mov o1.z, r0.x
mov o2.x, v[0][2].x
emit
mov o0.xzw, v[0][0].xyzw
add o0.y, v[0][0].y, cb0[0].w
mov o1.xy, v[0][1].xyxx
mov o1.z, r0.x
mov o2.x, v[0][2].x
emit
mov o0.xzw, v[1][0].xyzw
add o0.y, v[1][0].y, cb0[0].w
mov o1.xy, v[0][1].xyxx
mov o1.z, r0.x
mov o2.x, v[0][2].x
emit
ret

// twice: two instances of the geometry shader, the k-th into slice 2 k; its vertices and registers by numbers it works out
gs_5_0
in  v0.xyzw SV_Position 0
in  v1.xy   TEXCOORD 0
in  v2.x    TEXCOORD 1 uint
out o0.xyzw SV_Position 0
out o1.xyz  TEXCOORD 0
out o2.x    TEXCOORD 1 uint
out o2.y    SV_RenderTargetArrayIndex 0 uint
dcl_input_siv v[3][0].xyzw, position
dcl_input v[3][1].xy
dcl_input v[3][2].x
dcl_input vGSInstanceID
dcl_indexrange v[3][0].xyzw, 2
dcl_temps 1
dcl_inputprimitive triangle
dcl_gsinstancecount 2
dcl_stream m0
dcl_outputtopology trianglestrip
dcl_output_siv o0.xyzw, position
dcl_output o1.xyz
dcl_output o2.x
dcl_output_siv o2.y, rendertarget_array_index
dcl_maxout 3
mov r0.xz, l(0, 0, 1, 0)
loop
  uge r0.y, r0.x, l(3)
  breakc_nz r0.y
  mov o0.xyzw, v[r0.x][0].xyzw
  mov o1.xyz, v[r0.x][r0.z].xyxx
  mov o2.x, v[r0.x][2].x
  ishl o2.y, vGSInstanceID, l(1)
  emit_stream m0
  iadd r0.x, r0.x, l(1)
endloop
ret

// passed: the triangle as it is, with a number of the shader's own for the primitive
gs_4_0
in  v0.xyzw SV_Position 0
in  v1.xy   TEXCOORD 0
in  v2.x    TEXCOORD 1 uint
out o0.xyzw SV_Position 0
out o1.xy   TEXCOORD 0
out o2.x    SV_PrimitiveID 0
dcl_input_siv v[3][0].xyzw, position
dcl_input v[3][1].xy
dcl_inputprimitive triangle
dcl_outputtopology trianglestrip
dcl_output_siv o0.xyzw, position
dcl_output o1.xy
dcl_output_sgv o2.x, primitive_id
dcl_maxout 3
mov o0.xyzw, v[0][0].xyzw
mov o1.xy, v[0][1].xyxx
mov o2.x, l(5)
emit
mov o0.xyzw, v[1][0].xyzw
mov o1.xy, v[1][1].xyxx
mov o2.x, l(5)
emit
mov o0.xyzw, v[2][0].xyzw
mov o1.xy, v[2][1].xyxx
mov o2.x, l(5)
emit
ret

// counted: twice the primitive's number and 1 as the number, in one register with floats. The shader's own number of the
// primitive is first in the signature and has no register; the first input it reads is one by a number it works out
gs_4_0
in  vPrim   SV_PrimitiveID 0
in  v0.xyzw SV_Position 0
in  v1.xy   TEXCOORD 0
in  v2.x    TEXCOORD 1 uint
out o0.xyzw SV_Position 0
out o1.xyz  TEXCOORD 0
out o1.w    SV_PrimitiveID 0
dcl_input vPrim
dcl_input_siv v[3][0].xyzw, position
dcl_input v[3][1].xy
dcl_indexrange v[3][0].xyzw, 2
dcl_temps 2
dcl_inputprimitive triangle
dcl_outputtopology trianglestrip
dcl_output_siv o0.xyzw, position
dcl_output o1.xyz
dcl_output_sgv o1.w, primitive_id
dcl_maxout 3
mov r0.x, l(0)
loop
  uge r0.y, r0.x, l(3)
  breakc_nz r0.y
  mov r1.x, l(0)
  mov r1.xy, v[r0.x][r1.x + 1].xyxx
  mul o1.xyz, r1.xyxx, l(1.0, 1.0, 0.0, 0.0)
  mov o0.xyzw, v[r0.x][0].xyzw
  ishl r1.z, vPrim, l(1)
  iadd o1.w, r1.z, l(1)
  emit
  iadd r0.x, r0.x, l(1)
endloop
ret

// points: it makes points, which is not drawn
gs_4_0
in  v0.xyzw SV_Position 0
in  v1.xy   TEXCOORD 0
in  v2.x    TEXCOORD 1 uint
out o0.xyzw SV_Position 0
out o1.xyz  TEXCOORD 0
out o2.x    TEXCOORD 1 uint
dcl_input_siv v[3][0].xyzw, position
dcl_input v[3][1].xy
dcl_input v[3][2].x
dcl_inputprimitive triangle
dcl_outputtopology pointlist
dcl_output_siv o0.xyzw, position
dcl_output o1.xyz
dcl_output o2.x
dcl_maxout 1
mov o0.xyzw, v[0][0].xyzw
mov o1.xyz, v[0][1].xyxx
mov o2.x, v[0][2].x
emit
ret

// the pixel shader: of the value, the vertex's number, the primitive's and the instance's, what its cb0 takes of each; all
// of the triangle's first vertex
ps_5_0
in  v0.xyzw SV_Position 0
in  v1.xyz  TEXCOORD 0
in  v2.x    TEXCOORD 1 uint
out o0.xyzw SV_Target 0
dcl_constantbuffer cb0[1], immediateIndexed
dcl_input_ps constant v1.xyz
dcl_input_ps constant v2.x
dcl_output o0.xyzw
dcl_temps 1
mov r0.xyz, v1.xyzx
utof r0.w, v2.x
dp4 o0.x, r0.xyzw, cb0[0].xyzw
mov o0.yzw, l(0.0, 0.0, 0.0, 1.0)
ret

// a pixel shader of the value and the number that the geometry shader gives the primitive: in a register of its own
ps_5_0
in  v0.xyzw SV_Position 0
in  v1.xy   TEXCOORD 0
in  v2.x    SV_PrimitiveID 0
out o0.xyzw SV_Target 0
dcl_input_ps_sgv constant v2.x, primitive_id
dcl_input_ps constant v1.xy
dcl_output o0.xyzw
dcl_temps 1
utof r0.x, v2.x
add o0.x, v1.x, r0.x
mov o0.yzw, l(0.0, 0.0, 0.0, 1.0)
ret

// the same, the number in a register with floats
ps_5_0
in  v0.xyzw SV_Position 0
in  v1.xyz  TEXCOORD 0
in  v1.w    SV_PrimitiveID 0
out o0.xyzw SV_Target 0
dcl_input_ps_sgv constant v1.w, primitive_id
dcl_input_ps constant v1.xy
dcl_output o0.xyzw
dcl_temps 1
utof r0.x, v1.w
add o0.x, v1.x, r0.x
mov o0.yzw, l(0.0, 0.0, 0.0, 1.0)
ret
