// SPDX-License-Identifier: GPL-2.0-or-later
// Private data (rt/private_data.c): what an app keeps with a Direct3D object under a GUID of its own.
#pragma once
#include "rt.h"
// counts an interface that is an object of the caller's own runtime, one more (add) or one less; 0: it is none of them
typedef int (*PrivateOwn)(u64 iface, int add);
void rt_private_set(Cpu *c, int iface, PrivateOwn own);   // SetPrivateData(object, GUID, size, bytes), or SetPrivateDataInterface(object, GUID, interface)
void rt_private_get(Cpu *c, PrivateOwn own);              // GetPrivateData(object, GUID, &size, bytes)
void rt_privates_gone(const void *object);                // the object ends: its data goes, its interfaces are let go
void rt_private_release(Cpu *c);                          // calls the Release of the app's own interfaces let go so far
