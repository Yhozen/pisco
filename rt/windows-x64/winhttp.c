// SPDX-License-Identifier: GPL-2.0-or-later
// WinHTTP on a machine with no network: the user has no proxy set
#include "../rt.h"

// (WINHTTP_CURRENT_USER_IE_PROXY_CONFIG {auto detect, script's address, proxy, bypass}): nothing is set
IMP(winhttp, WinHttpGetIEProxyConfigForCurrentUser) { if (!ARG(0)) { SET_LAST_ERROR(87); RET(0); return; } memset((void *)GP(ARG(0)), 0, 32); RET(1); }
IMP(winhttp, WinHttpCloseHandle) { SET_LAST_ERROR(6); RET(0); }   // no handle is ever made
// (WINHTTP_PROXY_INFO *: how to connect, the proxy (+8), what goes past it (+16)): no proxy was ever set for WinHTTP
// (WINHTTP_ACCESS_TYPE_NO_PROXY 1)
IMP(winhttp, WinHttpGetDefaultProxyConfiguration) { if (!ARG(0)) { SET_LAST_ERROR(87); RET(0); return; } memset((void *)GP(ARG(0)), 0, 24); M32(ARG(0)) = 1; RET(1); }
