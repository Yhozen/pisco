// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/vulkan/vktextures.c's fragment shader: one level (the push constants' lod) of a combined image sampler
// (which == 0) or of a sampled image with a separate sampler (which == 1).
#version 450
layout(set = 0, binding = 0) uniform sampler2D combined;
layout(set = 0, binding = 1) uniform texture2D separate_image;
layout(set = 0, binding = 2) uniform sampler separate_sampler;
layout(push_constant) uniform Push { vec4 rect; float lod; int which; } pc;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 o;
void main() {
  if (pc.which == 0) o = textureLod(combined, uv, pc.lod);
  else o = textureLod(sampler2D(separate_image, separate_sampler), uv, pc.lod);
}
