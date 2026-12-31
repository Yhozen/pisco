// SPDX-License-Identifier: GPL-2.0-or-later
// I/O completion ports: a queue of packets {bytes, key, OVERLAPPED *} that threads wait for. An app posts its own
// (libuv wakes its loop so), and a file given to a port has one posted for each read and write that succeeds, here
// before the call returns (rt/files.c). One that fails at once posts none: the caller has its error. A socket may be given
// to a port too: nothing arrives on a machine with no network, so it posts none. Shared by the 32- and 64-bit runtimes.
// The port waits as a semaphore does (rt/process.c counts its packets), so the clocks and the time-outs are rt_wait's, but
// the thread that began to wait last is released first, as Windows says of ports. The number of threads that may run at a
// time is not kept: every thread that waits gets a packet when there is one. A port is not among the objects
// WaitForSingleObject is for: such a wait would take a packet's count and leave the packet.
#include "../rt.h"

// Object.refs counts the port's handles; `users` the files given to it and the calls that wait on it. Its memory goes with
// the last of both
typedef struct Packet { struct Packet *next; u64 key, ov; u32 bytes; } Packet;
typedef struct { Packet *first, **end; int users; } Queue;
#define QUEUE(o) ((Queue *)GP((o)->view))
#define NO_FILE (~0ull >> (64 - 8 * PTR_SIZE))   // INVALID_HANDLE_VALUE of a HANDLE's width

static Object *port_of(u64 h) { Object *o = rt_handle_get(h); return o && o->type == OBJ_PORT ? o : 0; }
static void release(Object *o, int user) { // (rt_wait_lock held)
  Queue *q = QUEUE(o); if ((q->users -= user) || o->refs) return;
  for (Packet *p = q->first, *n; p; p = n) { n = p->next; free(p); }
  free(q); free(o);
}
static int post(Object *o, u32 bytes, u64 key, u64 ov) { // 0: its handles are closed
  Packet *p = calloc(1, sizeof *p); p->bytes = bytes; p->key = key; p->ov = ov;
  pthread_mutex_lock(&rt_wait_lock);
  int open = o->refs > 0;
  if (open) { Queue *q = QUEUE(o); *q->end = p; q->end = &p->next; o->count++; rt_signal(); }
  pthread_mutex_unlock(&rt_wait_lock);
  if (!open) free(p);
  return open;
}
// a file's read or write has succeeded (rt/files.c), and the file is closed (rt/process.c, rt_wait_lock held)
void rt_port_file_done(Object *file, u64 ov, u32 bytes) { if (file->port && !(file->modes & FILE_SKIP_PORT)) post((Object *)GP(file->port), bytes, file->key, ov); }
void rt_port_file_closed(Object *file) { if (file->port) release((Object *)GP(file->port), 1); }
// the port's last handle is closed: the waits on it end (ERROR_ABANDONED_WAIT_0), files given to it or not (rt_wait_lock held)
void rt_port_closed(Object *o) { o->signaled = 1; rt_signal(); release(o, 0); }
// a wait on the port begins, and is over: any wait, WaitForSingleObject's too (rt/process.c rt_wait, rt_wait_lock held)
void rt_port_held(Object *o, int held) { if (held) QUEUE(o)->users++; else release(o, 1); }

// (file or INVALID_HANDLE_VALUE, port or 0, key, threads)
IMP(kernel32, CreateIoCompletionPort) {
  u64 file = ARG(0), h = ARG(1); int none = file == NO_FILE; Object *f = none ? 0 : rt_handle_get(file), *o = h ? port_of(h) : 0;
  int sock = !none && !f && file >= 0x100 && file < 0x1000;   // a SOCKET (ws2_32.c)
  // in Windows' order (fixtures/ioport): the first handle, whether anything is asked for, the file's FILE_FLAG_OVERLAPPED,
  // whether it has a port already, which it keeps for good, and then the port
  u32 e = !none && !sock && (!f || f->type != OBJ_FILE || f->fd == -2) ? 6 : (none && h) || (f && (!(f->modes & FILE_OVERLAPPED) || f->port)) ? 87 : h && !o ? 6 : 0;   // (-2: a folder's search, rt/files.c)
  if (e) { SET_LAST_ERROR(e); RET(0); return; }
  if (!o) { o = rt_object_new(OBJ_PORT); Queue *q = calloc(1, sizeof *q); q->end = &q->first; o->view = (uptr)q; h = rt_handle_new(o); }
  if (f) { pthread_mutex_lock(&rt_wait_lock); QUEUE(o)->users++; f->key = ARG(2); f->port = (uptr)o; pthread_mutex_unlock(&rt_wait_lock); }
  RET(h);
}
IMP(kernel32, PostQueuedCompletionStatus) { // (port, bytes, key, OVERLAPPED *): the three are the app's own, given back as they are
  Object *o = port_of(ARG(0)); if (!o || !post(o, (u32)ARG(1), ARG(2), ARG(3))) { SET_LAST_ERROR(6); RET(0); return; }
  RET(1);
}
static Object *enter(u64 h) {
  pthread_mutex_lock(&rt_wait_lock); Object *o = port_of(h); if (o) QUEUE(o)->users++; pthread_mutex_unlock(&rt_wait_lock);
  return o;
}
static void leave(Object *o) { pthread_mutex_lock(&rt_wait_lock); release(o, 1); pthread_mutex_unlock(&rt_wait_lock); }
// the first packet: the one a wait has counted, or (`more`) one nobody has yet; 0 if there is none
static Packet *next_packet(Object *o, int more) {
  pthread_mutex_lock(&rt_wait_lock);
  Queue *q = QUEUE(o); Packet *p = !more || o->count > 0 ? q->first : 0;
  if (p) { if (more) o->count--; if (!(q->first = p->next)) q->end = &q->first; }
  pthread_mutex_unlock(&rt_wait_lock);
  return p;
}
// Without a packet: FALSE, *OVERLAPPED * is 0 and the bytes and the key are left alone. Every packet here is of something
// that succeeded, so with one it is TRUE
IMP(kernel32, GetQueuedCompletionStatus) { // (port, &bytes, &key, &OVERLAPPED *, ms)
  u64 h = ARG(0); Object *o = enter(h); if (ARG(3)) MP(ARG(3)) = 0;
  if (!o) { SET_LAST_ERROR(6); RET(0); return; }
  u32 got = rt_wait(c, 1, &h, 0, (u32)ARG(4)); Packet *p = got ? 0 : next_packet(o, 0); leave(o);
  if (!p) { SET_LAST_ERROR(got == 0x102 ? 258 : 735); RET(0); return; }   // WAIT_TIMEOUT, ERROR_ABANDONED_WAIT_0
  if (ARG(1)) M32(ARG(1)) = p->bytes;
  if (ARG(2)) MP(ARG(2)) = p->key;
  if (ARG(3)) MP(ARG(3)) = p->ov;
  free(p); RET(1);
}
// (port, OVERLAPPED_ENTRY array {key, OVERLAPPED *, internal: the status, bytes}, count, &taken, ms, alertable): waits for
// one, and takes what else is there. An alertable wait that made its thread's queued calls instead: FALSE, WAIT_IO_COMPLETION
IMP(kernel32, GetQueuedCompletionStatusEx) {
  u64 h = ARG(0), at = ARG(1); u32 n = (u32)ARG(2), k = 0;
  if (!at || !n || !ARG(3)) { SET_LAST_ERROR(87); RET(0); return; }
  Object *o = enter(h); M32(ARG(3)) = 0;
  if (!o) { SET_LAST_ERROR(6); RET(0); return; }
  u32 got = ((u32)ARG(5) ? rt_wait_alertable : rt_wait)(c, 1, &h, 0, (u32)ARG(4));
  for (Packet *p = got ? 0 : next_packet(o, 0); p; p = k < n ? next_packet(o, 1) : 0) {
    MP(at) = p->key; MP(at + PTR_SIZE) = p->ov; MP(at + 2 * PTR_SIZE) = 0; M32(at + 3 * PTR_SIZE) = p->bytes;
    at += 4 * PTR_SIZE; k++; free(p);
  }
  leave(o); M32(ARG(3)) = k;
  if (!k) SET_LAST_ERROR(got == 0x102 ? 258 : got == 0xC0 ? 192 : 735);
  RET(k != 0);
}
// (file, flags), kept for good once set: FILE_SKIP_COMPLETION_PORT_ON_SUCCESS (1), no packet for a call that has succeeded
// when it returns, which is every one here; FILE_SKIP_SET_EVENT_ON_HANDLE (2): the file's own signal, which nothing sets here
IMP(kernel32, SetFileCompletionNotificationModes) {
  u64 h = ARG(0); Object *f = rt_handle_get(h); int sock = !f && h >= 0x100 && h < 0x1000;
  if (!sock && (!f || f->type != OBJ_FILE || f->fd == -2)) { SET_LAST_ERROR(6); RET(0); return; }
  u8 flags = (u8)ARG(1);   // (a UCHAR: the caller leaves the register's other bits as they were)
  if (flags & ~3) { SET_LAST_ERROR(87); RET(0); return; }
  if (f && (flags & 1)) f->modes |= FILE_SKIP_PORT;
  RET(1);
}
// (file, OVERLAPPED *, &bytes, wait): reads and writes end before they return, and leave their status and their byte
// count in the OVERLAPPED (Internal, InternalHigh: rt/files.c); ERROR_IO_INCOMPLETE while one is pending
IMP(kernel32, GetOverlappedResult) {
  u64 o = ARG(1); u32 st = M32(o); __atomic_thread_fence(__ATOMIC_ACQUIRE);   // (the bytes are there when the status is: rt/files.c)
  if (st == 0x103) { SET_LAST_ERROR(996); RET(0); return; }   // STATUS_PENDING
  if (ARG(2)) M32(ARG(2)) = M32(o + PTR_SIZE);
  if (st) { SET_LAST_ERROR(st == 0xC0000011u ? 38 : st == 0xC0000120u ? 995 : 31); RET(0); return; }   // STATUS_END_OF_FILE: ERROR_HANDLE_EOF; STATUS_CANCELLED: ERROR_OPERATION_ABORTED; ERROR_GEN_FAILURE
  RET(1);
}
// (file, OVERLAPPED *, &bytes, ms, alertable): the same, waiting for at most that long. Only a pipe no client opens is ever
// pending (ConnectNamedPipe), so a wait for it, on its event or on the file, ends with the time: WAIT_TIMEOUT
IMP(kernel32, GetOverlappedResultEx) {
  u64 o = ARG(1); u32 ms = (u32)ARG(3);
  if (M32(o) == 0x103 && ms) { u64 h = MP(o + 2 * PTR_SIZE + 8); h = (h ? h : ARG(0)) & ~1ull; if (rt_wait(c, 1, &h, 0, ms)) { SET_LAST_ERROR(258); RET(0); return; } }
  imp_kernel32_GetOverlappedResult(c);
}
// (file, OVERLAPPED * or 0): reads and writes have ended before anyone can cancel them: ERROR_NOT_FOUND. A pipe's pending
// connect ends with STATUS_CANCELLED and sets its event. (With 0 it is not found: the pipe does not keep whose it is)
IMP(kernel32, CancelIoEx) {
  Object *o = rt_handle_get(ARG(0)); u64 ov = ARG(1);
  if (!o || o->type != OBJ_FILE) { SET_LAST_ERROR(6); RET(0); return; }
  if (!ov || M32(ov) != 0x103) { SET_LAST_ERROR(1168); RET(0); return; }
  MP(ov) = 0xC0000120u; MP(ov + PTR_SIZE) = 0;
  Object *e = rt_handle_get(MP(ov + 2 * PTR_SIZE + 8) & ~1ull);
  if (e && e->type == OBJ_EVENT) { pthread_mutex_lock(&rt_wait_lock); e->signaled = 1; rt_signal(); pthread_mutex_unlock(&rt_wait_lock); }
  RET(1);
}
