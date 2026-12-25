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

// a triangle over the whole target, its corners at depths w of 1, 2 and 3, made of the vertex's number; 31 outputs beside
// the position, more than WebGPU passes on. The second corner has 1 in the first, second and fourth, the others 0
vs_5_0
in  v0.x SV_VertexID 0
out o0.xyzw SV_Position 0
out o1.x TEXCOORD 0
out o2.x TEXCOORD 1
out o3.x TEXCOORD 2
out o4.x TEXCOORD 3
out o5.x TEXCOORD 4
out o6.x TEXCOORD 5
out o7.x TEXCOORD 6
out o8.x TEXCOORD 7
out o9.x TEXCOORD 8
out o10.x TEXCOORD 9
out o11.x TEXCOORD 10
out o12.x TEXCOORD 11
out o13.x TEXCOORD 12
out o14.x TEXCOORD 13
out o15.x TEXCOORD 14
out o16.x TEXCOORD 15
out o17.x TEXCOORD 16
out o18.x TEXCOORD 17
out o19.x TEXCOORD 18
out o20.x TEXCOORD 19
out o21.x TEXCOORD 20
out o22.x TEXCOORD 21
out o23.x TEXCOORD 22
out o24.x TEXCOORD 23
out o25.x TEXCOORD 24
out o26.x TEXCOORD 25
out o27.x TEXCOORD 26
out o28.x TEXCOORD 27
out o29.x TEXCOORD 28
out o30.x TEXCOORD 29
out o31.x TEXCOORD 30
dcl_input_sgv v0.x, vertex_id
dcl_output_siv o0.xyzw, position
dcl_output o1.x
dcl_output o2.x
dcl_output o3.x
dcl_output o4.x
dcl_output o5.x
dcl_output o6.x
dcl_output o7.x
dcl_output o8.x
dcl_output o9.x
dcl_output o10.x
dcl_output o11.x
dcl_output o12.x
dcl_output o13.x
dcl_output o14.x
dcl_output o15.x
dcl_output o16.x
dcl_output o17.x
dcl_output o18.x
dcl_output o19.x
dcl_output o20.x
dcl_output o21.x
dcl_output o22.x
dcl_output o23.x
dcl_output o24.x
dcl_output o25.x
dcl_output o26.x
dcl_output o27.x
dcl_output o28.x
dcl_output o29.x
dcl_output o30.x
dcl_output o31.x
dcl_temps 2
utof r0.x, v0.x
eq r0.yz, r0.xxxx, l(0.0, 1.0, 2.0, 0.0)
and r0.yz, r0.yyzy, l(0x3f800000, 0x3f800000, 0x3f800000, 0x3f800000)
add r0.w, r0.x, l(1.0)
mad r1.x, r0.z, l(4.0), l(-1.0)
mad r1.y, r0.y, l(4.0), l(-1.0)
mul o0.xy, r1.xyxx, r0.wwww
mul o0.z, r0.w, l(0.5)
mov o0.w, r0.w
mov o1.x, r0.y
mov o2.x, r0.y
add o3.x, r0.x, l(5.0)
mov o4.x, r0.y
mov o5.x, l(5.0)
mov o6.x, l(6.0)
mov o7.x, l(7.0)
mov o8.x, l(8.0)
mov o9.x, l(9.0)
mov o10.x, l(10.0)
mov o11.x, l(11.0)
mov o12.x, l(12.0)
mov o13.x, l(13.0)
mov o14.x, l(14.0)
mov o15.x, l(15.0)
mov o16.x, l(16.0)
mov o17.x, l(17.0)
mov o18.x, l(18.0)
mov o19.x, l(19.0)
mov o20.x, l(20.0)
mov o21.x, l(21.0)
mov o22.x, l(22.0)
mov o23.x, l(23.0)
mov o24.x, l(24.0)
mov o25.x, l(25.0)
mov o26.x, l(26.0)
mov o27.x, l(27.0)
mov o28.x, l(28.0)
mov o29.x, l(29.0)
mov o30.x, l(30.0)
mov o31.x, l(31.0)
ret

// its first four outputs, each interpolated in another way
ps_5_0
in  v0.xyzw SV_Position 0
in  v1.x TEXCOORD 0
in  v2.x TEXCOORD 1
in  v3.x TEXCOORD 2
in  v4.x TEXCOORD 3
out o0.xyzw SV_Target 0
dcl_input_ps linear noperspective v1.x
dcl_input_ps linear centroid v2.x
dcl_input_ps constant v3.x
dcl_input_ps linear noperspective centroid v4.x
dcl_output o0.xyzw
mov o0.x, v1.x
mov o0.y, v2.x
mov o0.z, v3.x
mov o0.w, v4.x
ret
