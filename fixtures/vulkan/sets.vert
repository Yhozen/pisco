// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/vulkan/vksets.c's vertex shader: a rectangle (a strip of four vertices, no vertex buffer) from the object's
// uniforms, at its dynamic offset, and its tint.
#version 450
layout(set = 0, binding = 0) uniform Obj { vec4 rect; vec4 tint; } obj;
layout(location = 0) out vec2 uv;
layout(location = 1) out vec4 tint;
void main() {
  int i = gl_VertexIndex;
  vec2 c = vec2((i & 1) != 0 ? 1.0 : 0.0, (i & 2) != 0 ? 1.0 : 0.0);
  gl_Position = vec4(mix(obj.rect.xy, obj.rect.zw, c), 0.0, 1.0);
  uv = c; tint = obj.tint;
}
