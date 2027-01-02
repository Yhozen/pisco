// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
#include <windows.h>
#include <winhttp.h>
#include <stdio.h>
#include <string.h>
int main(void) {
  DWORD t0 = GetTickCount();
  HINTERNET s = WinHttpOpen(L"spike", WINHTTP_ACCESS_TYPE_NO_PROXY, 0, 0, 0), c = WinHttpConnect(s, L"example.com", 443, 0);
  HINTERNET r = WinHttpOpenRequest(c, L"GET", L"/", 0, 0, 0, WINHTTP_FLAG_SECURE);
  if (!WinHttpSendRequest(r, 0, 0, 0, 0, 0, 0) || !WinHttpReceiveResponse(r, 0)) { printf("https failed: %lu after %lu ms\n", GetLastError(), GetTickCount() - t0); return 1; }
  DWORD code = 0, n = sizeof code, got = 0; char buf[200];
  WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, 0, &code, &n, 0); WinHttpReadData(r, buf, sizeof buf - 1, &got); buf[got] = 0;
  printf("https ok: status %lu, %lu bytes read, title seen %d, %lu ms\n", code, got, strstr(buf, "Example") != 0, GetTickCount() - t0);
  return 0;
}
