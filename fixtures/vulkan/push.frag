// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/vulkan/vkpush.c's fragment shader: the push constants' colour.
#version 450
layout(push_constant) uniform Push { vec4 rect; vec4 colour; } pc;
layout(location = 0) out vec4 o;
void main() {
  o = pc.colour;
}
