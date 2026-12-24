// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-many/late.h: buffers read back between a frame's draws, for offs.c and moves.c (--late). late_copy
// copies the first 16 bytes of a buffer into a staging one and sends the batch, so the draws after it are in another
// list, which the page's back end draws while the bytes of up to 16 lists before it are still to come home. A copy is
// mapped LATE_LAG copies later and must have what the buffer had when it was asked for.
#define LATE_LAG 18
static ID3D11Buffer *late_to[LATE_LAG]; static unsigned char late_want[LATE_LAG][16]; static int late_asked, late_right;
static void late_map(int k) {
  D3D11_MAPPED_SUBRESOURCE m; check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)late_to[k], 0, D3D11_MAP_READ, 0, &m), "Map (a late copy)");
  late_right += !memcmp(m.pData, late_want[k], 16); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)late_to[k], 0);
}
static void late_copy(ID3D11Buffer *from, const void *want) {
  static const D3D11_BUFFER_DESC d = {16, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0}; static const D3D11_BOX box = {0, 0, 0, 16, 1, 1};
  int k = late_asked++ % LATE_LAG;
  if (late_to[k]) late_map(k); else check(ID3D11Device_CreateBuffer(dev, &d, 0, &late_to[k]), "CreateBuffer (staging)");
  memcpy(late_want[k], want, 16);
  ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)late_to[k], 0, 0, 0, 0, (ID3D11Resource *)from, 0, &box); ID3D11DeviceContext_Flush(ctx);
}
static void late_end(const char *name) {
  for (int k = 0; k < LATE_LAG && k < late_asked; k++) late_map(k);
  printf("%s: late: %d of %d copies right, each mapped %d copies later\n", name, late_right, late_asked, LATE_LAG);
}
