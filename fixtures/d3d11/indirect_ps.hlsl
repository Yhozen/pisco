// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11/indirect: the instance's colour times a texel of level 2 of a BC1 texture (a level of 2 x 2, smaller
// than its block; white there, black on the other levels) and one of level 1 of an R8 texture (255 there, 0 elsewhere)
Texture2D<float4> bc : register(t0);
Texture2D<float> r8 : register(t1);
float4 main(float4 pos : SV_Position, float4 col : COLOR) : SV_Target {
  return col * bc.Load(int3(0, 0, 2)) * r8.Load(int3(1, 1, 1));
}
