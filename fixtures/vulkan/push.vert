// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/vulkan/vkpush.c's vertex shader: a rectangle (a strip of four vertices, no vertex buffer) whose corners,
// in clip space, are the push constants' rect (x0, y0, x1, y1).
#version 450
layout(push_constant) uniform Push { vec4 rect; vec4 colour; } pc;
void main() {
  int i = gl_VertexIndex;
  gl_Position = vec4((i & 1) != 0 ? pc.rect.z : pc.rect.x, (i & 2) != 0 ? pc.rect.w : pc.rect.y, 0.0, 1.0);
}
