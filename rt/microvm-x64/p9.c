// SPDX-License-Identifier: GPL-2.0-or-later
// virtio's 9P transport (virtio 1.2, section 5.3) on the transport of virtio.c, with SW_9P=<folder>: a folder of the
// machine's state file (an AgentFS database, web/state.mjs) shared with the guest as a 9P2000.L file system, tag
// "state": `mount -t 9p -o trans=virtio,version=9p2000.L state /mnt`. One queue. Each request is a chain: the driver's
// T-message in the descriptors the device reads, room for the R-message in those it writes (a zero-copy read or write
// spreads them over more descriptors: the message is their concatenation).
//
// The server is the host's (web/p9.mjs): a request goes to it whole (host_p9) and its answer comes back before
// host_p9 returns, so no request is ever in flight at a poll, and a snapshot never holds one. What the server knows of
// each fid (its inode in the database, whether it is open, its user) is a table in this memory (P9Fid), which the
// host reads and writes: a snapshot holds the fids, and a machine that goes on from it finds its open files.
#include "machine.h"

typedef struct { u32 flags, uid; u64 ino; } P9Fid;   // flags: 1 in use, 2 open, 8 open to append
enum { NFIDS = 8192, MSIZE = 512 * 1024, TAG_LEN = 5 };
HOST("p9_open") void host_p9_open(u32 fids, u32 n, u32 msize);   // the 9P share: its fid table (n P9Fid: flags, uid, inode) and largest message; again after a restore
HOST("p9") u32 host_p9(u32 req, u32 len, u32 reply, u32 cap);   // a 9P2000.L T-message -> its R-message at reply (at most cap bytes), answered before it returns: its length
static P9Fid *fids; static u8 *req, *rep;
static const char tag[] = "state";

static void notify(VDev *d, unsigned qi);
static u32 config(VDev *d, u32 off) {   // tag_len (u16), then the tag
  (void)d; u8 b[4] = { 0 };
  for (unsigned k = 0; k < 4; k++) { u32 at = off + k; b[k] = at == 0 ? TAG_LEN : at == 1 ? 0 : at - 2 < TAG_LEN ? (u8)tag[at - 2] : 0; }
  return b[0] | b[1] << 8 | b[2] << 16 | (u32)b[3] << 24;
}
static VDev dev = { .id = 9, .features = 1, .nq = 1, .q = { { .num = 256 } }, .config = config, .notify = notify };   // MOUNT_TAG

static void notify(VDev *d, unsigned qi) {
  VQueue *q = &d->q[qi]; u16 head; int any = 0;
  while (virtio_pop(q, &head)) {
    static VDesc v[260]; unsigned n = virtio_chain(q, head, v, 260); u32 len = 0, cap = 0;   // (one request at a time)
    for (unsigned k = 0; k < n; k++) {
      if (v[k].flags & 2) { cap += v[k].len; continue; }
      u32 m = v[k].len < MSIZE - len ? v[k].len : MSIZE - len;
      phys_read(v[k].addr, req + len, m); len += m;
    }
    u32 got = host_p9((u32)(uptr)req, len, (u32)(uptr)rep, cap < MSIZE ? cap : MSIZE), put = 0;
    for (unsigned k = 0; k < n && put < got; k++) {
      if (!(v[k].flags & 2)) continue;
      u32 m = v[k].len < got - put ? v[k].len : got - put;
      phys_write(v[k].addr, rep + put, m); put += m;
    }
    virtio_push(q, head, put); any = 1;
  }
  if (any) virtio_interrupt(d);
}

void p9_init(void) {
  const char *e = getenv("SW_9P"); if (!e || !*e || !strcmp(e, "0")) return;
  fids = calloc(NFIDS, sizeof *fids); req = malloc(MSIZE); rep = malloc(MSIZE);
  if (!fids || !req || !rep) rt_fatal("machine: no memory for the 9P device");
  host_p9_open((u32)(uptr)fids, NFIDS, MSIZE);
  virtio_add(&dev);
}
// a snapshot goes on: the host (another process, maybe) is told again where the fids are
void p9_restored(void) { if (fids) host_p9_open((u32)(uptr)fids, NFIDS, MSIZE); }
