// SPDX-License-Identifier: GPL-2.0-or-later
// The service control manager (advapi32.dll) of a PC on which no service of any app is installed: it can be asked, and has
// none of the name (first for GOG Galaxy's own Galaxy64.dll, which starts its client's service before it speaks to it).
// Measured on Windows 11, by a program with no administrator's rights: OpenSCManager gives a handle for CONNECT,
// ENUMERATE_SERVICE, QUERY_LOCK_STATUS, READ_CONTROL and GENERIC_READ, and ERROR_ACCESS_DENIED for what changes something.
// The services Windows itself has are not listed either: a program that asks for one is told the same.
#include "../rt.h"
#define MANAGER 0x5E900040u
static u32 name_error(const char *n) { return !*n || strchr(n, '/') || strchr(n, '\\') ? 123 : 1060; }   // ERROR_INVALID_NAME, ERROR_SERVICE_DOES_NOT_EXIST
static void open_manager(Cpu *c, const char *machine, const char *database, u32 access) {
  u32 e = machine && *machine ? 1722 : database && *database && strcasecmp(database, "ServicesActive") ? 123 : access & ~0x820A0015u ? 5 : 0;   // RPC_S_SERVER_UNAVAILABLE: no other computer
  if (e) SET_LAST_ERROR(e);
  RET(e ? 0 : MANAGER);
}
static void open_service(Cpu *c, const char *n) { SET_LAST_ERROR(ARG(0) != MANAGER ? 6 : n ? name_error(n) : 487); RET(0); }
IMP(advapi32, OpenSCManagerA) { open_manager(c, ARG(0) ? GSTR(ARG(0)) : 0, ARG(1) ? GSTR(ARG(1)) : 0, (u32)ARG(2)); }   // (computer, database, access)
IMP(advapi32, OpenSCManagerW) { char *m = ARG(0) ? rt_narrow(GWSTR(ARG(0))) : 0, *d = ARG(1) ? rt_narrow(GWSTR(ARG(1))) : 0; open_manager(c, m, d, (u32)ARG(2)); free(m); free(d); }
IMP(advapi32, OpenServiceA) { open_service(c, ARG(1) ? GSTR(ARG(1)) : 0); }   // (manager, name, access)
IMP(advapi32, OpenServiceW) { char *n = ARG(1) ? rt_narrow(GWSTR(ARG(1))) : 0; open_service(c, n); free(n); }
IMP(advapi32, CloseServiceHandle) { int ok = ARG(0) == MANAGER; if (!ok) SET_LAST_ERROR(6); RET(ok); }
// of a service: there is none to have a handle of
IMP(advapi32, QueryServiceStatus) { SET_LAST_ERROR(6); RET(0); }
IMP(advapi32, StartServiceA) { SET_LAST_ERROR(6); RET(0); }
IMP(advapi32, StartServiceW) { SET_LAST_ERROR(6); RET(0); }
IMP(advapi32, ControlService) { SET_LAST_ERROR(6); RET(0); }
