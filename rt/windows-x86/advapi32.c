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
