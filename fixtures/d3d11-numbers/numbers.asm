// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-numbers/numbers.asm: numbers.c's shaders, in the assembly of tools/dxbc-wgsl/dxbc-asm.mjs
// (../d3d11-draws/header.mjs makes them bytes). Each vertex is a point: the pixel it falls on keeps what the vertex
// shader read. This one: the vertex's place and tag (slot 0), a second tag (slot 1), the instance's place and tag
// (slot 2), and both numbers
vs_5_0
in  v0.x PLACE 0
in  v1.x TAG 0
in  v2.x TAG 1
in  v3.x ROW 0
in  v4.x TAG 2
in  v5.x SV_VertexID 0
in  v6.x SV_InstanceID 0
out o0.xyzw SV_Position 0
out o1.xyzw TEXCOORD 0
out o2.x TEXCOORD 1
dcl_input v0.x
dcl_input v1.x
dcl_input v2.x
dcl_input v3.x
dcl_input v4.x
dcl_input_sgv v5.x, vertex_id
dcl_input_sgv v6.x, instance_id
dcl_output_siv o0.xyzw, position
dcl_output o1.xyzw
dcl_output o2.x
mov o0.x, v0.x
mov o0.y, v3.x
mov o0.zw, l(0.0, 0.0, 0.5, 1.0)
utof o1.x, v5.x
utof o1.y, v6.x
mov o1.z, v1.x
mov o1.w, v2.x
mov o2.x, v4.x
ret

// the same, of a shader that reads neither number (its signature names them, its code does not declare them)
vs_5_0
in  v0.x PLACE 0
in  v1.x TAG 0
in  v2.x TAG 1
in  v3.x ROW 0
in  v4.x TAG 2
in  v5.x SV_VertexID 0
in  v6.x SV_InstanceID 0
out o0.xyzw SV_Position 0
out o1.xyzw TEXCOORD 0
out o2.x TEXCOORD 1
dcl_input v0.x
dcl_input v1.x
dcl_input v2.x
dcl_input v3.x
dcl_input v4.x
dcl_output_siv o0.xyzw, position
dcl_output o1.xyzw
dcl_output o2.x
mov o0.x, v0.x
mov o0.y, v3.x
mov o0.zw, l(0.0, 0.0, 0.5, 1.0)
mov o1.xy, l(77.0, 77.0, 0.0, 0.0)
mov o1.z, v1.x
mov o1.w, v2.x
mov o2.x, v4.x
ret

// no vertex buffer: the pixel is the vertex's number, the row the instance's (16 x 4 pixels)
vs_5_0
in  v0.x SV_VertexID 0
in  v1.x SV_InstanceID 0
out o0.xyzw SV_Position 0
out o1.xyzw TEXCOORD 0
out o2.x TEXCOORD 1
dcl_input_sgv v0.x, vertex_id
dcl_input_sgv v1.x, instance_id
dcl_output_siv o0.xyzw, position
dcl_output o1.xyzw
dcl_output o2.x
dcl_temps 1
utof r0.x, v0.x
utof r0.y, v1.x
mad o0.x, r0.x, l(0.125), l(-0.9375)
mad o0.y, r0.y, l(-0.5), l(0.75)
mov o0.zw, l(0.0, 0.0, 0.5, 1.0)
mov o1.xy, r0.xyxx
mov o1.zw, l(0.0, 0.0, 0.0, 0.0)
mov o2.x, l(0.0)
ret

// the place, the tag and the row as in the first; and inputs whose elements are of another kind of number: this shader's
// types are uint4, float2 and uint, the layout's R32G32B32A32_FLOAT, R32G32_UINT and R32_SINT. It has their bits
vs_5_0
in  v0.x PLACE 0
in  v1.x TAG 0
in  v2.x ROW 0
in  v3.xyzw BITS 0 uint
in  v4.xy BITS 1
in  v5.x BITS 2 uint
out o0.xyzw SV_Position 0
out o1.xyzw TEXCOORD 0
out o2.x TEXCOORD 1
dcl_input v0.x
dcl_input v1.x
dcl_input v2.x
dcl_input v3.xyzw
dcl_input v4.xy
dcl_input v5.x
dcl_output_siv o0.xyzw, position
dcl_output o1.xyzw
dcl_output o2.x
dcl_temps 1
mov o0.x, v0.x
mov o0.y, v2.x
mov o0.zw, l(0.0, 0.0, 0.5, 1.0)
mov o1.x, v3.x
mov o1.y, v3.w
mov o1.z, v1.x
mov o1.w, v4.y
ushr r0.x, v5.x, l(24)
utof o2.x, r0.x
ret

ps_5_0
in  v0.xyzw SV_Position 0
in  v1.xyzw TEXCOORD 0
in  v2.x TEXCOORD 1
out o0.xyzw SV_Target 0
out o1.x SV_Target 1
dcl_input_ps linear v1.xyzw
dcl_input_ps linear v2.x
dcl_output o0.xyzw
dcl_output o1.x
mov o0.xyzw, v1.xyzw
mov o1.x, v2.x
ret

// the same, its outputs declared as integers: the bits of the floats
ps_5_0
in  v0.xyzw SV_Position 0
in  v1.xyzw TEXCOORD 0
in  v2.x TEXCOORD 1
out o0.xyzw SV_Target 0 uint
out o1.x SV_Target 1 int
dcl_input_ps linear v1.xyzw
dcl_input_ps linear v2.x
dcl_output o0.xyzw
dcl_output o1.x
mov o0.xyzw, v1.xyzw
mov o1.x, v2.x
ret

// the place and the row as in the first, and nothing else
vs_5_0
in  v0.x PLACE 0
in  v1.x TAG 0
in  v2.x TAG 1
in  v3.x ROW 0
in  v4.x TAG 2
out o0.xyzw SV_Position 0
dcl_input v0.x
dcl_input v3.x
dcl_output_siv o0.xyzw, position
mov o0.x, v0.x
mov o0.y, v3.x
mov o0.zw, l(0.0, 0.0, 0.5, 1.0)
ret

// an input and a constant
ps_5_0
in  v0.xyzw SV_Position 0
in  v1.xyzw TEXCOORD 0
out o0.xyzw SV_Target 0
dcl_input_ps linear v1.xyzw
dcl_output o0.xyzw
add o0.xyzw, v1.xyzw, l(1.0, 2.0, 3.0, 4.0)
ret

// the same, the input the only one: no position in its signature
ps_5_0
in  v0.xyzw TEXCOORD 0
out o0.xyzw SV_Target 0
dcl_input_ps linear v0.xyzw
dcl_output o0.xyzw
add o0.xyzw, v0.xyzw, l(1.0, 2.0, 3.0, 4.0)
ret

// four inputs, of which the first vertex shader gives two: the others, of floats and an integer, with a constant
ps_5_0
in  v0.xyzw SV_Position 0
in  v1.xyzw TEXCOORD 0
in  v2.x TEXCOORD 1
in  v3.xy TEXCOORD 2
in  v4.x TEXCOORD 3 uint
out o0.xyzw SV_Target 0
dcl_input_ps linear v1.xyzw
dcl_input_ps linear v2.x
dcl_input_ps linear v3.xy
dcl_input_ps constant v4.x
dcl_output o0.xyzw
dcl_temps 1
utof r0.x, v4.x
mov o0.x, v1.z
mov o0.y, v2.x
add o0.z, v3.y, l(3.0)
add o0.w, r0.x, l(4.0)
ret
