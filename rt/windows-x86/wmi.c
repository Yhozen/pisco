// SPDX-License-Identifier: GPL-2.0-or-later
// Windows Management (WMI), as far as a game asks it how much video memory there is: the locator, its connection to a
// namespace, the instances of Win32_VideoController (one adapter) and that adapter's AdapterRAM: 1 GiB, the figure
// DXGI gives a 32-bit program (dxgi.c, docs/spec/base.md). id Tech 4 asks at its first start, and takes 64 MB and its
// smallest textures when nobody answers (docs/prey.md).
// Any other class is an invalid one and any other property is not found, so a caller's fallback runs as before (the
// DirectX SDK's check for XInput pads asks for Win32_PNPEntity, and its video memory code for the adapter's PNPDeviceID
// first). Nothing here is in the app's heap: Tag has that code, and draws in the order of its objects' addresses, so a
// block of ours among them changed its Direct3D calls (docs/speed.md).
#include "../windows/com.h"

#define E_POINTER 0x80004003u
#define E_NOINTERFACE 0x80004002u
#define IUNKNOWN "00000000-0000-0000-c000-000000000046"
#define WBEM_S_FALSE 1u
#define WBEM_E_NOT_FOUND 0x80041002u
#define WBEM_E_INVALID_CLASS 0x80041010u
enum { LOCATOR, SERVICES, LIST, OBJECT, KINDS };
static const char *const iids[KINDS] = {"dc12a687-737f-11cf-884d-00aa004b2e24", "9556dc99-828c-11cf-a37e-00aa003240c7",
  "027947e1-d731-11ce-a357-000000000001", "dc12a681-737f-11cf-884d-00aa004b2e24"};
typedef struct { u32 vtable, refs, kind, given; } Wmi;   // given: a list whose one adapter was handed out
#define SELF ((Wmi *)GP(ARG(0)))
static u32 make(int kind);
static int same(u64 text, const char *name) {   // class and property names: whatever the case
  if (!text) return 0;
  const wchar16 *w = GWSTR(text);
  for (;; w++, name++) { if ((*w >= 'A' && *w <= 'Z' ? *w + 32 : *w) != (*name >= 'A' && *name <= 'Z' ? *name + 32 : *name)) return 0; if (!*name) return 1; }
}
static void query(Cpu *c) {   // (this, iid, &object)
  if (!ARG(2)) { RET(E_POINTER); return; }
  int ok = com_is_iid(ARG(1), iids[SELF->kind]) || com_is_iid(ARG(1), IUNKNOWN);
  M32(ARG(2)) = ok ? (u32)ARG(0) : 0; if (ok) SELF->refs++;
  RET(ok ? 0 : E_NOINTERFACE);
}
static void release(Cpu *c) { RET(--SELF->refs); }
IMP(ole32, IWbemLocator_QueryInterface) { query(c); }
IMP(ole32, IWbemLocator_AddRef) { RET(++SELF->refs); }
IMP(ole32, IWbemLocator_Release) { release(c); }
IMP(ole32, IWbemServices_QueryInterface) { query(c); }
IMP(ole32, IWbemServices_AddRef) { RET(++SELF->refs); }
IMP(ole32, IWbemServices_Release) { release(c); }
IMP(ole32, IEnumWbemClassObject_QueryInterface) { query(c); }
IMP(ole32, IEnumWbemClassObject_AddRef) { RET(++SELF->refs); }
IMP(ole32, IEnumWbemClassObject_Release) { release(c); }
IMP(ole32, IWbemClassObject_QueryInterface) { query(c); }
IMP(ole32, IWbemClassObject_AddRef) { RET(++SELF->refs); }
IMP(ole32, IWbemClassObject_Release) { release(c); }

IMP(ole32, IWbemLocator_ConnectServer) {   // (this, namespace, user, password, locale, flags, authority, context, &services)
  if (!ARG(8)) { RET(E_POINTER); return; }
  M32(ARG(8)) = make(SERVICES); RET(0);
}
IMP(ole32, IWbemServices_CreateInstanceEnum) {   // (this, class, flags, context, &list)
  if (!ARG(4)) { RET(E_POINTER); return; }
  int video = same(ARG(1), "Win32_VideoController");
  M32(ARG(4)) = video ? make(LIST) : 0; RET(video ? 0 : WBEM_E_INVALID_CLASS);
}
// (this, language, query, flags, context, &list): no query is read, so none finds its class
IMP(ole32, IWbemServices_ExecQuery) { if (ARG(5)) M32(ARG(5)) = 0; RET(WBEM_E_INVALID_CLASS); }
IMP(ole32, IEnumWbemClassObject_Reset) { SELF->given = 0; RET(0); }
IMP(ole32, IEnumWbemClassObject_Next) {   // (this, timeout, count, objects[], &returned): S_FALSE when fewer than count
  u32 n = ARG(2) && !SELF->given;
  if (!ARG(3)) { RET(E_POINTER); return; }
  if (n) { M32(ARG(3)) = make(OBJECT); SELF->given = 1; }
  if (ARG(4)) M32(ARG(4)) = n;
  RET(n == (u32)ARG(2) ? 0 : WBEM_S_FALSE);
}
IMP(ole32, IWbemClassObject_Get) {   // (this, name, flags, VARIANT *, &type, &flavour)
  if (ARG(3)) memset((void *)GP(ARG(3)), 0, 16);   // VT_EMPTY: the DirectX SDK's code clears it after an error too
  if (!same(ARG(1), "AdapterRAM")) { RET(WBEM_E_NOT_FOUND); return; }
  if (ARG(3)) { M16(ARG(3)) = 3; M32(ARG(3) + 8) = 1u << 30; }   // VT_I4
  if (ARG(4)) M32(ARG(4)) = 19;   // CIM_UINT32
  if (ARG(5)) M32(ARG(5)) = 0;
  RET(0);
}

// the methods in vtable order with the bytes each removes (wbemcli.h): ours, and a named stub for each other
u64 rt_kept_import(void (*fn)(Cpu *), const char *full, int bytes);   // process.c
typedef struct { void (*fn)(Cpu *); const char *name; int bytes; } Slot;
#define HAS(i, m, bytes) {imp_ole32_##i##_##m, "ole32.dll!" #i "::" #m, bytes}
#define NOT(i, m, bytes) {0, "ole32.dll!" #i "::" #m, bytes}
static const Slot locator_slots[] = {
  HAS(IWbemLocator, QueryInterface, 12), HAS(IWbemLocator, AddRef, 4), HAS(IWbemLocator, Release, 4),
  HAS(IWbemLocator, ConnectServer, 36)};
static const Slot services_slots[] = {
  HAS(IWbemServices, QueryInterface, 12), HAS(IWbemServices, AddRef, 4), HAS(IWbemServices, Release, 4),
  NOT(IWbemServices, OpenNamespace, 24), NOT(IWbemServices, CancelAsyncCall, 8),
  NOT(IWbemServices, QueryObjectSink, 12), NOT(IWbemServices, GetObject, 24), NOT(IWbemServices, GetObjectAsync, 20),
  NOT(IWbemServices, PutClass, 20), NOT(IWbemServices, PutClassAsync, 20), NOT(IWbemServices, DeleteClass, 20),
  NOT(IWbemServices, DeleteClassAsync, 20), NOT(IWbemServices, CreateClassEnum, 20),
  NOT(IWbemServices, CreateClassEnumAsync, 20), NOT(IWbemServices, PutInstance, 20),
  NOT(IWbemServices, PutInstanceAsync, 20), NOT(IWbemServices, DeleteInstance, 20),
  NOT(IWbemServices, DeleteInstanceAsync, 20), HAS(IWbemServices, CreateInstanceEnum, 20),
  NOT(IWbemServices, CreateInstanceEnumAsync, 20), HAS(IWbemServices, ExecQuery, 24),
  NOT(IWbemServices, ExecQueryAsync, 24), NOT(IWbemServices, ExecNotificationQuery, 24),
  NOT(IWbemServices, ExecNotificationQueryAsync, 24), NOT(IWbemServices, ExecMethod, 32),
  NOT(IWbemServices, ExecMethodAsync, 28)};
static const Slot list_slots[] = {
  HAS(IEnumWbemClassObject, QueryInterface, 12), HAS(IEnumWbemClassObject, AddRef, 4),
  HAS(IEnumWbemClassObject, Release, 4), HAS(IEnumWbemClassObject, Reset, 4), HAS(IEnumWbemClassObject, Next, 20),
  NOT(IEnumWbemClassObject, NextAsync, 12), NOT(IEnumWbemClassObject, Clone, 8), NOT(IEnumWbemClassObject, Skip, 12)};
static const Slot object_slots[] = {
  HAS(IWbemClassObject, QueryInterface, 12), HAS(IWbemClassObject, AddRef, 4), HAS(IWbemClassObject, Release, 4),
  NOT(IWbemClassObject, GetQualifierSet, 8), HAS(IWbemClassObject, Get, 24), NOT(IWbemClassObject, Put, 20),
  NOT(IWbemClassObject, Delete, 8), NOT(IWbemClassObject, GetNames, 20), NOT(IWbemClassObject, BeginEnumeration, 8),
  NOT(IWbemClassObject, Next, 24), NOT(IWbemClassObject, EndEnumeration, 4),
  NOT(IWbemClassObject, GetPropertyQualifierSet, 12), NOT(IWbemClassObject, Clone, 8),
  NOT(IWbemClassObject, GetObjectText, 12), NOT(IWbemClassObject, SpawnDerivedClass, 12),
  NOT(IWbemClassObject, SpawnInstance, 12), NOT(IWbemClassObject, CompareTo, 12),
  NOT(IWbemClassObject, GetPropertyOrigin, 12), NOT(IWbemClassObject, InheritsFrom, 8),
  NOT(IWbemClassObject, GetMethod, 20), NOT(IWbemClassObject, PutMethod, 20), NOT(IWbemClassObject, DeleteMethod, 8),
  NOT(IWbemClassObject, BeginMethodEnumeration, 8), NOT(IWbemClassObject, NextMethod, 20),
  NOT(IWbemClassObject, EndMethodEnumeration, 4), NOT(IWbemClassObject, GetMethodQualifierSet, 12),
  NOT(IWbemClassObject, GetMethodOrigin, 12)};
static u32 make(int kind) {
  static const struct { const Slot *slots; u32 count; } tables[KINDS] = {{locator_slots, sizeof locator_slots / sizeof(Slot)},
    {services_slots, sizeof services_slots / sizeof(Slot)}, {list_slots, sizeof list_slots / sizeof(Slot)}, {object_slots, sizeof object_slots / sizeof(Slot)}};
  static u32 vtables[KINDS][32]; static Wmi pool[32]; static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
  pthread_mutex_lock(&lock);
  u32 *vt = vtables[kind]; if (!vt[0]) for (u32 i = 0; i < tables[kind].count; i++) { const Slot *s = &tables[kind].slots[i]; vt[i] = (u32)rt_kept_import(s->fn, s->name, s->bytes); }
  Wmi *o = 0; for (u32 i = 0; i < 32 && !o; i++) if (!pool[i].refs) o = &pool[i];
  if (!o) o = calloc(1, sizeof *o);   // (33 of them held at once)
  *o = (Wmi){(u32)(uptr)vt, 1, (u32)kind, 0};
  pthread_mutex_unlock(&lock);
  return (u32)(uptr)o;
}
// CoCreateInstance's class (ole32.c asks): CLSID_WbemLocator
u32 rt_wmi_class(u64 clsid, u64 iid, u64 out) {
  if (!com_is_iid(clsid, "4590f811-1d3a-11d0-891f-00aa004b2e24")) return 0x80040154u;
  if (!com_is_iid(iid, iids[LOCATOR]) && !com_is_iid(iid, IUNKNOWN)) return E_NOINTERFACE;
  M32(out) = make(LOCATOR);
  return 0;
}
