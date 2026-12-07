// SPDX-License-Identifier: GPL-2.0-or-later
// A software HEVC decoder for a page whose browser has none (WebCodecs without HEVC: Chrome on Linux, Firefox):
// libde265 (LGPL-3.0-or-later, web/hevc/README.md) behind a few exports, built to wasm by web/hevc/build.sh and run in
// web/browser/hevc-worker.js. Annex B access units in, pictures out as RGBA at the size asked (the Android
// runtime's video ring: rt/android-x64/host.c), each with its time.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "libde265/de265.h"

extern "C" {
__attribute__((export_name("hevc_alloc"))) uint8_t *hevc_alloc(int n) { return (uint8_t *)malloc(n); }
__attribute__((export_name("hevc_release"))) void hevc_release(uint8_t *p) { free(p); }
__attribute__((export_name("hevc_new"))) de265_decoder_context *hevc_new(void) {
  de265_decoder_context *c = de265_new_decoder();
  de265_set_parameter_bool(c, DE265_DECODER_PARAM_SUPPRESS_FAULTY_PICTURES, 1);
  return c;
}
__attribute__((export_name("hevc_free"))) void hevc_free(de265_decoder_context *c) { de265_free_decoder(c); }
__attribute__((export_name("hevc_reset"))) void hevc_reset(de265_decoder_context *c) { de265_reset(c); }
// an access unit (Annex B) at its time (µs); then decode what can be decoded. 0, or a libde265 error
__attribute__((export_name("hevc_push"))) int hevc_push(de265_decoder_context *c, const uint8_t *data, int len, int64_t pts) {
  de265_error e = de265_push_data(c, data, len, pts, 0);
  if (e != DE265_OK) return e;
  de265_push_end_of_frame(c);
  // until it waits for input, or for its pictures to be taken (hevc_picture; the next push goes on), or it says
  // anything else (a warning too: decoding again does not clear one)
  for (int more = 1, k = 0; more && k < 1000; k++) {
    e = de265_decode(c, &more);
    if (e == DE265_ERROR_WAITING_FOR_INPUT_DATA || e == DE265_ERROR_IMAGE_BUFFER_FULL) break;
    if (e != DE265_OK) return de265_isOK(e) ? 0 : e;
  }
  return 0;
}
// the next picture, if one is ready: 4:2:0 YUV (BT.709, limited range) to RGBA at w x h (each output pixel the
// source pixel it falls on), its time into *pts; 1, or 0 when none is ready
__attribute__((export_name("hevc_picture"))) int hevc_picture(de265_decoder_context *c, uint8_t *rgba, int w, int h, int64_t *pts) {
  const de265_image *img = de265_get_next_picture(c);
  if (!img) return 0;
  int sw = de265_get_image_width(img, 0), sh = de265_get_image_height(img, 0), ys, us, vs;
  const uint8_t *Y = de265_get_image_plane(img, 0, &ys), *U = de265_get_image_plane(img, 1, &us), *V = de265_get_image_plane(img, 2, &vs);
  *pts = de265_get_image_PTS(img);
  for (int oy = 0; oy < h; oy++) {
    int sy = (int)((int64_t)oy * sh / h);
    const uint8_t *yr = Y + sy * ys, *ur = U + (sy >> 1) * us, *vr = V + (sy >> 1) * vs;
    uint8_t *o = rgba + (size_t)oy * w * 4;
    for (int ox = 0; ox < w; ox++) {
      int sx = (int)((int64_t)ox * sw / w);
      int yy = (yr[sx] - 16) * 298, u = ur[sx >> 1] - 128, v = vr[sx >> 1] - 128;
      int r = (yy + 459 * v + 128) >> 8, g = (yy - 55 * u - 136 * v + 128) >> 8, b = (yy + 541 * u + 128) >> 8;
      o[0] = r < 0 ? 0 : r > 255 ? 255 : r; o[1] = g < 0 ? 0 : g > 255 ? 255 : g; o[2] = b < 0 ? 0 : b > 255 ? 255 : b; o[3] = 255;
      o += 4;
    }
  }
  de265_release_next_picture(c);
  return 1;
}
}
