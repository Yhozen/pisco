// SPDX-License-Identifier: GPL-2.0-or-later
// GeForce Experience's SDK (GfeSDK.dll: video highlights, recorded by that program) as it answers on a PC without it: for
// apps whose recipe names the library (`geforce`) and says the runtime answers for the DLL ([dll] "gfesdk.dll" = "builtin").
// NVGSDK_Create(&handle, input, response) returns an NVGSDK_RetCode, negative for a failure: here the SDK's code for no
// connection, as there is no program to connect to. (Which of its failures NVIDIA's DLL gives on such a PC was not
// measured.) What takes a handle is not answered and stops the run: none was given out. fixtures/win64libs/geforce.c calls
// it (tests/run.sh win64libs).
#include "../rt.h"

enum { NVGSDK_ERR_NO_CONNECTION = -1016 };
IMP(gfesdk, NVGSDK_Create) { if (rt_trace) rt_log("gfesdk: no GeForce Experience here"); if (ARG(0)) M64(ARG(0)) = 0; RET((u32)NVGSDK_ERR_NO_CONNECTION); }
