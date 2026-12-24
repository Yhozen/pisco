// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/vulkan/vkpush.c's second fragment shader: push constants whose first member is at offset 64, as vkQuake's are
// for its models (what is before them only the vertex shader reads). The alpha is the density.
#version 450
layout(push_constant) uniform Push { layout(offset = 64) vec3 fog_color; layout(offset = 76) float fog_density; } pc;
layout(location = 0) out vec4 o;
void main() {
  o = vec4(pc.fog_color, pc.fog_density);
}
