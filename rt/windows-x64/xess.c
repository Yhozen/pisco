// SPDX-License-Identifier: GPL-2.0-or-later
// Intel's XeSS (libxess.dll), an upscaler for Direct3D 12, on a device it does not support: for apps whose recipe names
// the library (`xess`) and says the runtime answers for the DLL ([dll] "libxess.dll" = "builtin"). XeSS is a set of
// compute shaders in DXIL that ask for Shader Model 6.4 or Intel's own extensions; its interface (xess.h, xess_d3d12.h of
// Intel's SDK) has an answer for a device without them, and an app then offers no XeSS.
// The functions an app calls to find out, and the one it cleans up with. What else takes a context is not answered and
// stops the run: none is made. fixtures/win64libs/xess.c calls them (tests/run.sh win64libs).
#include "../rt.h"

enum { XESS_RESULT_SUCCESS = 0, XESS_RESULT_ERROR_UNSUPPORTED_DEVICE = -1, XESS_RESULT_ERROR_INVALID_ARGUMENT = -4, XESS_RESULT_ERROR_INVALID_CONTEXT = -8 };

// xessGetVersion(xess_version_t *{u16 major, minor, patch, reserved})
IMP(libxess, xessGetVersion) {
  if (!ARG(0)) { RET((u32)XESS_RESULT_ERROR_INVALID_ARGUMENT); return; }
  M16(ARG(0)) = 1; M16(ARG(0) + 2) = 0; M16(ARG(0) + 4) = 0; M16(ARG(0) + 6) = 0;
  RET(XESS_RESULT_SUCCESS);
}
// xessD3D12CreateContext(ID3D12Device *, xess_context_handle_t *)
IMP(libxess, xessD3D12CreateContext) {
  if (rt_trace) rt_log("xess: this device is not supported");
  if (ARG(1)) M64(ARG(1)) = 0;
  RET((u32)XESS_RESULT_ERROR_UNSUPPORTED_DEVICE);
}
// xessDestroyContext(context): an app may call it with the null it was given
IMP(libxess, xessDestroyContext) { RET((u32)XESS_RESULT_ERROR_INVALID_CONTEXT); }
