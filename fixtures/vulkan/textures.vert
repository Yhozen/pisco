// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/vulkan/vktextures.c's vertex shader: a quad (a strip of four vertices, no vertex buffer) over the
// rectangle in push constants, its texture coordinates 0 to 1.
#version 450
layout(push_constant) uniform Push { vec4 rect; float lod; int which; } pc;
layout(location = 0) out vec2 uv;
void main() {
  vec2 t = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
  uv = t;
  gl_Position = vec4(mix(pc.rect.xy, pc.rect.zw, t), 0.0, 1.0);
}
