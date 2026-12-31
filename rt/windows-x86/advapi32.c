// SPDX-License-Identifier: GPL-2.0-or-later
// advapi32.dll for 32-bit desktop apps: the user's name, "player" (the base's C:\Documents and Settings\player), and
// userenv.dll's folder of that user, which is asked for with the process's token. The registry is rt/windows/registry.c, which both Windows
// runtimes link.
#include "../rt.h"

IMP(advapi32, GetUserNameA) { // (buffer, &size): the size with the zero
  const char *n = "player"; u32 need = (u32)strlen(n) + 1;
  if (!ARG(1) || M32(ARG(1)) < need) { if (ARG(1)) M32(ARG(1)) = need; SET_LAST_ERROR(122); RET(0); return; }
  strcpy(GSTR(ARG(0)), n); M32(ARG(1)) = need; RET(1);
}
IMP(advapi32, GetUserNameW) { // the same in UTF-16; the size in characters
  const char *n = "player"; u32 need = (u32)strlen(n) + 1;
  if (!ARG(1) || M32(ARG(1)) < need) { if (ARG(1)) M32(ARG(1)) = need; SET_LAST_ERROR(122); RET(0); return; }
  for (u32 i = 0; i < need; i++) M16(ARG(0) + 2 * i) = (u8)n[i];
  M32(ARG(1)) = need; RET(1);
}
// (process, access, &token): the token is a handle to the process, whose user is the only one there is
IMP(advapi32, OpenProcessToken) {
  u64 h = ARG(0), out = ARG(2); Object *o = h == PSEUDO_PROCESS ? 0 : rt_handle_get(h);
  if (h != PSEUDO_PROCESS && (!o || o->type != OBJ_PROCESS)) { SET_LAST_ERROR(6); RET(0); return; }   // ERROR_INVALID_HANDLE
  if (!out) { SET_LAST_ERROR(998); RET(0); return; }   // ERROR_NOACCESS
  M32(out) = (u32)rt_handle_new(rt_object_new(OBJ_PROCESS)); RET(1);
}
// (token, buffer, &characters): the user's folder; with too little room FALSE, ERROR_INSUFFICIENT_BUFFER and the
// characters it needs with its zero (PhysicsFS asks once for the size, then for the folder)
IMP(userenv, GetUserProfileDirectoryW) {
  static const char dir[] = "C:\\Documents and Settings\\player"; u64 to = ARG(1), size = ARG(2); Object *o = rt_handle_get(ARG(0));
  if (!o || o->type != OBJ_PROCESS) { SET_LAST_ERROR(6); RET(0); return; }
  if (!size) { SET_LAST_ERROR(87); RET(0); return; }
  u32 room = M32(size); M32(size) = sizeof dir;
  if (!to || room < sizeof dir) { SET_LAST_ERROR(122); RET(0); return; }
  for (u32 i = 0; i < sizeof dir; i++) M16(to + 2 * i) = (u8)dir[i];
  RET(1);
}

// ---- event tracing (ETW's classic providers) on a PC where no session records: a provider registers and its callback is
// never called, so it is never told to write. Windows has had these since 2000, so Microsoft's concurrency runtime,
// linked into programs of Visual C++ 2012 and 2013, calls them without a look at whether they are there
enum { TRACE_PROVIDER = 0x45540001, NO_HANDLE = 6 };
// (callback, its context, control GUID, GUIDs, their registrations, image, resource, TRACEHANDLE *): ERROR_SUCCESS; each registration's handle is 0
static void register_guids(Cpu *c) {
  if (!ARG(0) || !ARG(2) || !ARG(7)) { RET(87); return; }
  if (ARG(4)) for (u32 i = 0; i < (u32)ARG(3); i++) M32(ARG(4) + 8 * i + 4) = 0;
  M64(ARG(7)) = TRACE_PROVIDER; RET(0);
}
IMP(advapi32, RegisterTraceGuidsA) { register_guids(c); }
IMP(advapi32, RegisterTraceGuidsW) { register_guids(c); }
IMP(advapi32, UnregisterTraceGuids) { RET(ARG64(0) == TRACE_PROVIDER ? 0 : NO_HANDLE); }   // (TRACEHANDLE: 64 bits)
// what a provider asks in its callback, or of a session's handle: there is no session
IMP(advapi32, GetTraceLoggerHandle) { SET_LAST_ERROR(NO_HANDLE); RET64(~0ull); }   // INVALID_HANDLE_VALUE
IMP(advapi32, GetTraceEnableLevel) { SET_LAST_ERROR(NO_HANDLE); RET(0); }
IMP(advapi32, GetTraceEnableFlags) { SET_LAST_ERROR(NO_HANDLE); RET(0); }
IMP(advapi32, TraceEvent) { RET(NO_HANDLE); }
