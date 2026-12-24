// SPDX-License-Identifier: GPL-2.0-or-later
// Tobii's Stream Engine (stream_engine.dll), the client library of Tobii's eye trackers, on a PC with no eye tracker:
// for apps whose recipe names the library (`tobii`) and says the runtime answers for the DLL ([dll] "stream_engine.dll" =
// "builtin"). The library starts and stops, and finds no device: an app then plays as it does without a tracker.
// The functions are three of the nine Rise of the Tomb Raider imports (Stream Engine 0.7, its C API). Each returns a
// tobii_error_t, TOBII_ERROR_NO_ERROR (0) when it worked. The game calls only these three when no device is found; the
// other six (tobii_context_create and what takes a device's context) are not answered and stop the run.
// fixtures/win64libs/tobii.c calls them as the game does (tests/run.sh win64libs).
// - tobii_initialize(custom alloc, custom log): both may be NULL.
// - tobii_terminate().
// - tobii_enumerate_local_device_urls(receiver(url, user data), user data): calls the receiver once per tracker
//   connected; here, never.
#include "../rt.h"

enum { TOBII_ERROR_NO_ERROR = 0 };

IMP(stream_engine, tobii_initialize) { if (rt_trace) rt_log("tobii: initialised; no eye tracker here"); RET(TOBII_ERROR_NO_ERROR); }
IMP(stream_engine, tobii_terminate) { RET(TOBII_ERROR_NO_ERROR); }
IMP(stream_engine, tobii_enumerate_local_device_urls) { RET(TOBII_ERROR_NO_ERROR); }

// Tobii's Game Integration API (tobii_gameintegration_x64.dll), a layer over the Stream Engine:
// ITobiiGameIntegrationApi *GetApi(the game's name, ...). No object is made without a tracker: NULL, which an app takes for none
IMP(tobii_gameintegration_x64, GetApi) { if (rt_trace) rt_log("tobii: no eye tracker here"); RET(0); }
