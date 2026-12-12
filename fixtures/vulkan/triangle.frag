// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/vulkan/vktriangle.c's fragment shader: the vertices' colour plus a tint from push constants.
#version 450
layout(location = 0) in vec4 v_color;
layout(location = 0) out vec4 o;
layout(push_constant) uniform Push { vec4 tint; } pc;
void main() {
  o = v_color + pc.tint;
}
