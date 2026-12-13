// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/vulkan/vkdepth.c's vertex shader: a position with its depth and a colour from one vertex buffer, and an
// offset from a second one read once an instance.
#version 450
layout(location = 0) in vec3 pos;
layout(location = 1) in vec4 color;
layout(location = 2) in vec2 offset;
layout(location = 0) out vec4 v_color;
void main() {
  gl_Position = vec4(pos.xy + offset, pos.z, 1.0);
  v_color = color;
}
