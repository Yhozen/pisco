// SPDX-License-Identifier: GPL-2.0-or-later
// Small Windows functions the 64-bit runtimes' apps ask for: thread descriptions, environment variables (those of SW_ENVIRON; none without it),
// toolhelp snapshots (refused), advapi32's LsaOpenPolicy (refused: the caller's fallback runs).
#include "rt.h"
#include <strings.h>

IMP(kernel32, SetThreadDescription) { char *n = rt_narrow(GWSTR(ARG(1))); Object *o = ARG(0) == PSEUDO_THREAD ? THREAD(c)->handle : rt_handle_get(ARG(0)); if (o && o->type == OBJ_THREAD) { free(o->thread->name); o->thread->name = n; } else free(n); RET(0); }
IMP(advapi32, LsaOpenPolicy) { RET(0xC0000002u); } // STATUS_NOT_IMPLEMENTED: the caller's fallback
IMP(kernel32, SetThreadStackGuarantee) { if (ARG(0)) M32(ARG(0)) = 0; RET(1); }
IMP(kernel32, IsThreadAFiber) { RET(0); }
// SW_ENVIRON: "NAME=value" pairs with 0x1e between them, from whoever runs the app (docs/spec/host.md)
static const char *env_value(const char *name, size_t n, size_t *len) {
  const char *e = getenv("SW_ENVIRON");
  while (e && *e) {
    const char *end = strchr(e, 0x1e); size_t l = end ? (size_t)(end - e) : strlen(e);
    if (n && l > n && e[n] == '=' && !strncasecmp(e, name, n)) { *len = l - n - 1; return e + n + 1; }
    e = end ? end + 1 : 0;
  }
  return 0;
}
static void env_get(Cpu *c, int wide) { // (name, buffer, its characters): the value's length, or the room it takes with its zero
  char *n = wide ? rt_narrow(GWSTR(ARG(0))) : strdup(GSTR(ARG(0))); size_t l = 0; const char *v = env_value(n, strlen(n), &l); free(n);
  if (!v) { SET_LAST_ERROR(203); RET(0); return; }
  if ((u32)ARG(2) <= l) { RET(l + 1); return; }
  for (size_t i = 0; i <= l; i++) { u8 ch = i < l ? (u8)v[i] : 0; if (wide) M16(ARG(1) + 2 * i) = ch; else M8(ARG(1) + i) = ch; }
  SET_LAST_ERROR(0); RET(l);
}
IMP(kernel32, GetEnvironmentVariableW) { env_get(c, 1); }
IMP(kernel32, GetEnvironmentVariableA) { env_get(c, 0); }
IMP(kernel32, CreateWaitableTimerExW) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, CreateToolhelp32Snapshot) { SET_LAST_ERROR(50); RET(0xFFFFFFFFFFFFFFFFull); }
IMP(kernel32, Module32FirstW) { RET(0); }
IMP(kernel32, Module32NextW) { RET(0); }
