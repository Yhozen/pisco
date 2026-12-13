// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/vulkan/vkdepth.c's fragment shader: the vertices' colour.
#version 450
layout(location = 0) in vec4 v_color;
layout(location = 0) out vec4 o;
void main() {
  o = v_color;
}
