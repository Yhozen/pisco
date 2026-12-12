// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/vulkan/vktriangle.c's vertex shader: a position and a colour from one vertex buffer (two attributes).
#version 450
layout(location = 0) in vec2 pos;
layout(location = 1) in vec4 color;
layout(location = 0) out vec4 v_color;
void main() {
  gl_Position = vec4(pos, 0.0, 1.0);
  v_color = color;
}
