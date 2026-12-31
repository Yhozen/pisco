// SPDX-License-Identifier: GPL-2.0-or-later
// Private data of Direct3D 11's and 12's objects: what an app keeps with an object under a GUID of its own, bytes or an
// interface, which holds a reference until it is replaced or the object goes. Metro Exodus keeps a texture's staging copy
// so, on both: a runtime that forgets it makes the game take a new one each time, until it has none left and waits for ever.
// An object of ours is let go at once; another's Release is the app's code, called at the next call that can
// (rt_private_release).
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include "private_data.h"
#include "dxgi.h"

#define E_INVALIDARG 0x80070057u
#define DXGI_ERROR_NOT_FOUND 0x887A0002u
#define DXGI_ERROR_MORE_DATA 0x887A0003u
typedef struct Private { struct Private *next; const void *of; u8 guid[16]; u32 size; PrivateOwn own; int is_iface; u64 iface; u8 bytes[]; } Private;
static Private *privates[1024]; static u32 n_privates; static u64 *foreign; static u32 n_foreign;
static pthread_mutex_t private_lock = PTHREAD_MUTEX_INITIALIZER;
static Private **bucket(const void *o) { u64 a = (uptr)o; return &privates[(a >> 4 ^ a >> 14) & 1023]; }
static void private_free(Private *p) {   // out of the list, the lock not held
  if (p->is_iface && p->iface && !(p->own && p->own(p->iface, 0))) {
    pthread_mutex_lock(&private_lock); foreign = realloc(foreign, 8 * (n_foreign + 1)); foreign[n_foreign++] = p->iface; pthread_mutex_unlock(&private_lock);
  }
  free(p);
}
void rt_private_release(Cpu *c) {
  while (__atomic_load_n(&n_foreign, __ATOMIC_RELAXED)) {
    pthread_mutex_lock(&private_lock); u64 i = n_foreign ? foreign[--n_foreign] : 0; pthread_mutex_unlock(&private_lock);
    if (i) rt_guest_call(c, MP(MP(i) + 2 * PTR_SIZE), i, 0, 0, 0);
  }
}
void rt_privates_gone(const void *o) {
  if (!__atomic_load_n(&n_privates, __ATOMIC_RELAXED)) return;
  for (;;) {
    pthread_mutex_lock(&private_lock);
    Private **at = bucket(o); while (*at && (*at)->of != o) at = &(*at)->next;
    Private *p = *at; if (p) { *at = p->next; n_privates--; }
    pthread_mutex_unlock(&private_lock);
    if (!p) return;
    private_free(p);
  }
}
void rt_private_set(Cpu *c, int iface, PrivateOwn own) {   // null bytes or a null interface take what is there away
  u64 o = ARG(0), guid = ARG(1), data = iface ? ARG(2) : ARG(3); u32 size = iface ? PTR_SIZE : (u32)ARG(2);
  if (!guid || (!iface && data && !size)) { RET(E_INVALIDARG); return; }
  Private *p = 0;
  if (data) {
    p = calloc(1, sizeof *p + (iface ? 0 : size)); p->of = GP(o); memcpy(p->guid, (void *)GP(guid), 16); p->size = size; p->is_iface = iface; p->own = own;
    if (iface) { p->iface = data; if (!own || !own(data, 1)) rt_guest_call(c, MP(MP(data) + PTR_SIZE), data, 0, 0, 0); }
    else memcpy(p->bytes, (void *)GP(data), size);
  }
  u8 g[16]; memcpy(g, (void *)GP(guid), 16);
  pthread_mutex_lock(&private_lock);
  Private **at = bucket(GP(o)); while (*at && ((*at)->of != GP(o) || memcmp((*at)->guid, g, 16))) at = &(*at)->next;
  Private *old = *at; if (old) { *at = old->next; n_privates--; }
  if (p) { Private **head = bucket(GP(o)); p->next = *head; *head = p; n_privates++; }
  pthread_mutex_unlock(&private_lock);
  if (old) private_free(old);
  rt_private_release(c); RET(!data && !old ? 1 : 0);   // S_FALSE: there was nothing to take away
}
void rt_private_get(Cpu *c, PrivateOwn own) {   // an interface comes with a reference
  u64 o = ARG(0), guid = ARG(1), size = ARG(2), out = ARG(3); if (!guid || !size) { RET(E_INVALIDARG); return; }
  u8 g[16]; memcpy(g, (void *)GP(guid), 16); u32 room = M32(size), hr = DXGI_ERROR_NOT_FOUND, n = 0; u64 other = 0;
  pthread_mutex_lock(&private_lock);
  Private *p = *bucket(GP(o)); while (p && (p->of != GP(o) || memcmp(p->guid, g, 16))) p = p->next;
  if (p) {
    n = p->size; hr = !out || room >= n ? 0 : DXGI_ERROR_MORE_DATA;
    if (out && !hr) { if (p->is_iface) { MP(out) = p->iface; if (!own || !own(p->iface, 1)) other = p->iface; } else memcpy((void *)GP(out), p->bytes, n); }
  }
  pthread_mutex_unlock(&private_lock);
  if (other) rt_guest_call(c, MP(MP(other) + PTR_SIZE), other, 0, 0, 0);
  M32(size) = n; RET(hr);
}
