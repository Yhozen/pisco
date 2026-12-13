// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/vulkan/vksets.c's fragment shader: the set's texture times the object's tint.
#version 450
layout(set = 0, binding = 1) uniform sampler2D tex;
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 tint;
layout(location = 0) out vec4 o;
void main() { o = texture(tex, uv) * tint; }
