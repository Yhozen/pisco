// SPDX-License-Identifier: GPL-2.0-or-later
// Direct3D 11 (d3d11.dll): the device, its immediate context, resources, views, state objects and shaders, on the
// GPU ring as Direct3D 12's records (rt/d3d12_cmd.h). The back end (web/gpu/backend.js, null.js) cannot tell them
// from Direct3D 12's: shaders are found by their container's digest and bound by register (docs/ezengine.md, "The
// shader contract"), pipeline states are D3D12_GRAPHICS_PIPELINE_STATE_DESCs, and the context's calls become the
// words of a command list sent at Flush, Present and whenever the CPU must see what the GPU did.
//
// - One root signature for every draw: for the vertex and the pixel stage each a table of constant buffers (b0-b13),
//   unordered access views (u0-u7) and shader resources (t0-t127), and a table of samplers (s0-s15), with the stage's
//   visibility. A draw whose stage's bindings changed writes that stage's table into an arena of guest memory.
// - Buffers live in guest memory (the back end uploads what a submission reads and reads back what it writes). A
//   buffer the CPU writes again while the GPU may still read it (Map with DISCARD, UpdateSubresource) moves to its
//   next slot: other dynamic buffers have several, each at a 256-byte boundary. A constant buffer, and a dynamic
//   vertex or index buffer, has one slot at a time, cut from a slab shared by such buffers, and a new one at each such
//   write ("slots from the slabs"). Another default buffer has one of its own, until such a write comes: a small vertex
//   or index buffer then has slots from the slabs too, one with another use gets a second, and more of them up to a
//   limit (more_slots). Every write of the CPU to a buffer but a staging one is reported to the back end (GPU_RESOURCE_REPORTED: Unmap, UpdateSubresource), which keeps what it sent of a buffer on the GPU until then. A
//   buffer made without data has no memory until it is first written or bound.
// - Textures live on the GPU only: initial data, UpdateSubresource and a mapped dynamic texture's Unmap are
//   GPU_R_WRITE_TEXTURE records; a staging texture mapped for reading is read back by GPU_R_READ_TEXTURE.
// - The context holds a reference to everything bound, as Direct3D 11 does; an object whose last reference goes
//   is destroyed on the ring after the words that use it are sent, and its memory freed two presents later.
//
// One source for both Windows runtimes (rt/dxgi.h): the objects, their vtables and every pointer in a structure of
// the app's are the guest's width. Inside, what a pipeline state or a table holds is in Direct3D 12's 64-bit form
// whatever the guest (an input layout's elements are kept as D3D12_INPUT_ELEMENT_DESCs of 32 bytes).
#include <time.h>
#include "../gpu_ring.h"
#include "../dxgi.h"
#include "d3d11_layout.gen.h"

#define S_OK 0
#define S_FALSE 1
#define E_NOINTERFACE 0x80004002u
#define E_NOTIMPL 0x80004001u
#define E_INVALIDARG 0x80070057u
#define E_OUTOFMEMORY 0x8007000Eu
#define ring rt_gpu_ring
#define rec_begin rt_gpu_rec_begin
#define rec_end rt_gpu_rec_end
#define rec_words rt_gpu_rec_words
#define DXGI_ERROR_NOT_FOUND 0x887A0002u
#define DXGI_ERROR_WAS_STILL_DRAWING 0x887A000Au
#define E_POINTER 0x80004003u

enum { K_DEVICE, K_CONTEXT, K_BUFFER, K_TEX1D, K_TEX2D, K_TEX3D, K_SRV, K_RTV, K_DSV, K_UAV, K_VS, K_PS, K_GS, K_HS, K_DS, K_CS,
  K_IL, K_BLEND, K_RAST, K_DEPTH, K_SAMPLER, K_QUERY, K_LINKAGE, K_CMDLIST, K_ANNOTATION, K_COUNT };
#define D11MAGIC 0x44334431u
// every object: its vtable first (a COM pointer), then ours
typedef struct D11 { gptr vtbl; u32 magic, kind; s32 refs; u32 id; } D11;
typedef struct Res {
  D11 o; u32 dim, format, width, height, depth, mips, samples, usage, bind, cpu, misc, stride; // dim: 0 buffer, 1, 2, 3
  u32 late_b, late_at;                                     // a buffer the CPU reads: the batch whose copy used it last (0: none, or something else used it since), and that batch's words up to the copy
  u64 mem; u32 bytes, slot_bytes, slots, cur; u32 *busy;   // a buffer: `slots` copies of `bytes` in guest memory (0: none yet); busy: the batch that last used a slot
  u8 *held;                                                // ... and a slot's: the GPU wrote it, and its bytes are not in guest memory (gpu_wrote)
  u32 cleared;                                             // ... and the batch that last cleared a view of the current slot (clear_uav; 0: none): until it has run, guest memory has the bytes before
  u64 *maps;                                               // a texture: each subresource's mapped memory
  u32 last;                                                // the batch that last used it (a texture)
  u32 *reads;                                              // a texture: each subresource's read back asked for (ask_read)
  u8 wmapped;                                              // a buffer: mapped for writing, which Unmap reports
  u8 polled;                                               // a texture: mapped without waiting, so a copy into it asks for its read back
  u32 asked, quality;                                      // the sample count and quality the app asked for (samples: WebGPU's, 1 or 4)
  u8 pooled, moved; u32 slab, run; u8 *init;               // a buffer whose slot is a slab's (mem: the slot); moved: it had slots of its own before (move_to_slabs), or is one of in_slabs(); init: its initial data until it has one
  u32 writes;                                              // (SW_D3D11_STATS) a dynamic vertex or index buffer: the times it was mapped to write
  u32 copied, refused; double copied_at;                   // (SW_D3D11_STATS) a buffer the CPU reads: the frame (+ 1) and time of the last copy into it; the frame (+ 1) a Map of it was last answered DXGI_ERROR_WAS_STILL_DRAWING (0: read since)
} Res;
typedef struct { D11 o; Res *res; u32 w[8]; u32 format, dim; u64 first, count; } View; // w: the descriptor's words (rt/d3d12_cmd.h)
typedef struct { D11 o; u8 *code; u32 size, pso, n_t, n_s, told, prim; } Shader; // pso: a compute shader's pipeline state, once made; prim: a geometry shader's input primitive (3: triangles); told: the calls a skipped draw with it was said for (a geometry shader, a vertex shader of patches); n_t, n_s: its highest t and s register + 1
typedef struct { D11 o; u8 *elems; u32 n, bytes; } Layout;                            // D3D11_INPUT_ELEMENT_DESCs, names copied (bytes: theirs)
typedef struct State { D11 o; u8 desc[328]; struct State *next; } State;             // the D3D12 form of a blend, rasterizer or depth state; a sampler's descriptor; next: in its list of the states alive (state_made)
typedef struct Query { D11 o; u32 type, misc, done, at; u64 t; u32 answer; GpuAsks asks; } Query; // done: the batch of its End, at: that batch's words up to it (~0u: all of them); t: a timestamp's time, when it is the CPU's; answer: where the GPU's is, an occlusion count or its time (answer_new; 0: it has none); asks: GetData's before the answer

// (SW_D3D11_STATS) guest memory by kind, now: buffers' own by usage (default, immutable, dynamic, staging) and their
// slots' bytes, constant buffers' initial data kept until their first slot, shaders' bytecode, input layouts,
// textures' memory for Map (staging ones'; the others'); and the textures' bytes on the GPU (none in guest memory)
static struct { u64 own[4], n_own[4], used[4], init, shaders, n_shaders, layouts, maps[2], tex, n_tex; } mem;
// (SW_D3D11_STATS) dynamic vertex and index buffers: made, written more than once, their writes (with DISCARD, with
// NO_OVERWRITE); the writes when the frame began, the most in a frame, when the last 1,000 frames began
static struct { u64 made, again, maps[2], at, most, window_at; } dvb;
static void dvb_write(Res *r, u32 type) { if (r->usage == 2 && r->bind & 3) { dvb.maps[type == 5]++; if (++r->writes == 2) dvb.again++; } }
// (SW_D3D11_STATS) buffers mapped to read: how many frames after the last copy into them (0, 1, 2, 3, more; or never
// copied into), the time from the copy to the Map, how many the GPU was not done with, the time the Map waited; with
// D3D11_MAP_FLAG_DO_NOT_WAIT, answered DXGI_ERROR_WAS_STILL_DRAWING; and what the app does after that answer: maps it
// again in the same frame, in a later one, or copies into it again without having read it
static struct { u64 age[5], never, due, no_wait, refused, again, later, dropped; double since, waited; } reads;
static int stats_on; static u32 frames;
static void count_copy(Res *r) {
  if (!stats_on || r->dim || !(r->cpu & 0x20000)) return;
  if (r->refused) { reads.dropped++; r->refused = 0; }
  r->copied = frames + 1; r->copied_at = host_now_us();
}
static void count_read(Res *r, int no_wait, int due) {   // (asked, before any wait)
  if (!stats_on) return;
  if (r->refused) { if (r->refused == frames + 1) reads.again++; else reads.later++; r->refused = 0; }
  if (no_wait) reads.no_wait++;
  if (due) reads.due++;
  if (due && no_wait) { reads.refused++; r->refused = frames + 1; return; }
  if (!r->copied) { reads.never++; return; }
  u32 age = frames + 1 - r->copied; reads.age[age < 4 ? age : 4]++; reads.since += host_now_us() - r->copied_at;
}
static void mem_add(u64 *c, s64 n) { __atomic_fetch_add(c, (u64)n, __ATOMIC_RELAXED); }
static void own_count(Res *r, s64 sign) {   // a buffer's own memory made (1) or let go (-1)
  u32 u = r->usage & 3; mem_add(&mem.own[u], sign * (s64)r->slot_bytes * r->slots); mem_add(&mem.n_own[u], sign); mem_add(&mem.used[u], sign * (s64)r->bytes);
}
static u64 maps_bytes(Res *r); static u64 tex_bytes(Res *r); static u32 subs_of(Res *r);
static u32 next_id = GPU_ID_D3D11;
static u32 new_id(void) { return __atomic_fetch_add(&next_id, 1, __ATOMIC_RELAXED); }
static pthread_mutex_t d11_lock = PTHREAD_MUTEX_INITIALIZER;

// ---- vtables ----
static const char *const kind_name[K_COUNT] = {"Device", "Context", "Buffer", "Texture1D", "Texture2D", "Texture3D", "SRV", "RTV", "DSV", "UAV",
  "VertexShader", "PixelShader", "GeometryShader", "HullShader", "DomainShader", "ComputeShader", "InputLayout", "BlendState", "RasterizerState",
  "DepthStencilState", "SamplerState", "Query", "ClassLinkage", "CommandList", "Annotation"};
static u64 vtables[K_COUNT];
// "<Class>_<method>", then "Child_<method>" (IUnknown and ID3D11DeviceChild), else a named stub (rt/dxgi.c)
static u64 vtable(int k) {
  if (vtables[k]) return vtables[k];
  return vtables[k] = rt_com_layout_vtable("d3d11", &d3d11_layouts[k], "Child");
}
static void *obj_new(int k, size_t size) {
  D11 *o = calloc(1, size); o->vtbl = (gptr)vtable(k); o->magic = D11MAGIC; o->kind = (u32)k; o->refs = 1; o->id = new_id();
  return o;
}
static D11 *obj(u64 p) { D11 *o = (D11 *)GP(p); return p && o->magic == D11MAGIC ? o : 0; }
static Res *res_of(u64 p) { D11 *o = obj(p); return o && o->kind >= K_BUFFER && o->kind <= K_TEX3D ? (Res *)o : 0; }
static int parse_guid(const char *s, u8 out[16]) {
  unsigned a, b, c2, d[8];
  if (sscanf(s, "%8x-%4x-%4x-%2x%2x-%2x%2x%2x%2x%2x%2x", &a, &b, &c2, &d[0], &d[1], &d[2], &d[3], &d[4], &d[5], &d[6], &d[7]) != 11) return 0;
  memcpy(out, &a, 4); u16 bb = (u16)b, cc = (u16)c2; memcpy(out + 4, &bb, 2); memcpy(out + 6, &cc, 2);
  for (int i = 0; i < 8; i++) out[8 + i] = (u8)d[i];
  return 1;
}
static int iid_is(u64 riid, const char *s) { u8 g[16]; return riid && parse_guid(s, g) && !memcmp((void *)GP(riid), g, 16); }
static int has_iid(int k, u64 riid) { const ComLayout *l = &d3d11_layouts[k]; for (unsigned i = 0; i < l->iid_count; i++) if (iid_is(riid, l->iids[i])) return 1; return 0; }
// hands out o (a reference is the caller's to add) as QueryInterface does
static u32 give(D11 *o, u64 riid, u64 ppv) {
  if (!ppv) return E_POINTER;
  if (riid && !has_iid((int)o->kind, riid)) { MP(ppv) = 0; return E_NOINTERFACE; }
  MP(ppv) = (uptr)o; return S_OK;
}

// ---- the device and its context ----
typedef struct { D11 o; u32 level, flags; } Dev11;
enum { ST_VS, ST_PS, ST_GS, STAGES, ST_CS = STAGES };   // vertex, pixel, geometry (the stages with a table in the root signature); compute has its own
typedef struct {
  Shader *shader; Res *cb[14]; u32 cb_first[14], cb_count[14]; View *srv[128]; State *smp[16]; View *uav[8];
  u32 n_srv, n_smp;
  int dirty, smp_dirty; u64 table, smp_table; u64 cb_va[14]; u32 slots_sig, t_rows, s_rows;   // what the last tables were written with
} Stage;
// a context's words: Direct3D 12's command list words (rt/d3d12_cmd.h), a word with its count and then its operands
typedef struct { u32 *w; u32 n, cap; } Words;
static u32 *words_emit(Words *l, u32 op, u32 n) {
  if (l->n + n + 1 > l->cap) { l->cap = (l->n + n + 1) * 2 + 64; l->w = realloc(l->w, 4ull * l->cap); }
  u32 *p = l->w + l->n; p[0] = op | n << 16; l->n += n + 1;
  return p + 1;
}
// ... sent whole as one list executed on queue 0 (GPU_R_EXECUTE, as rt/gdk/d3d12.c's ExecuteCommandLists)
static void words_send(const u32 *w, u32 n) { u8 *p = rec_begin(GPU_R_EXECUTE, 4 + 4 * n); *(u32 *)p = GPU_EXECUTE_LATE; memcpy(p + 4, w, 4ull * n); rec_end(); }
// What a deferred context records (docs/ezengine.md#deferred-contexts): its calls, each with its arguments as the
// method read them and copies of what they point at, which ExecuteCommandList makes again on the immediate context.
// kind: a call; a write (Map with DISCARD: a[0] the resource, a[1] its subresource, a[2] the bytes, a[3] their
// size); the state a list begins with (a[0]: a Ctx holding it, after FinishCommandList kept the context's state).
// spec: the arguments after `this`, a letter each (defer).
enum { CALL_RUN, CALL_WRITE, CALL_STATE };
typedef struct { ImportFn fn; const char *spec; u32 kind; u64 a[10]; } Call;
typedef struct {
  Call *calls; u32 n, cap;
  D11 **objs; u32 n_objs, cap_objs;     // a reference to each object a call names, for as long as the list lives
  u8 **chunks; u32 n_chunks, cap_chunks; u8 *at; u32 left;   // the copies
} Rec;
typedef struct { D11 o; u32 flags; Rec rec; } CmdList;
typedef struct {
  D11 o;
  Words words; u32 batch, done, settled; u32 batch_head[4096], batch_at[4096];   // done: the last batch known run; settled: the last whose counts are known written; batch_head, batch_at: the ring's place after a batch's record, and of its first word
  Stage st[STAGES], cs; View *cs_uav[64]; u32 n_cs_uav;
  struct { Res *buf; u32 stride, offset; } vb[32]; u32 n_vb; Res *ib; u32 ib_format, ib_offset;
  Layout *il; u32 topology; State *blend, *rast, *depth; float blend_factor[4]; u32 sample_mask, stencil_ref;
  View *rtv[8], *dsv; u32 n_rtv;
  float vp[16][6]; u32 n_vp; s32 sc[16][4]; u32 n_sc;
  // what the words of this batch have said already (sent again after each flush)
  int fresh; u32 tables_sent, pso, topo_sent; int vb_dirty, ib_dirty, vp_dirty, rt_dirty, om_dirty; u64 vb_va[32]; u64 ib_va;
  u64 arena, arena_used; u64 arenas[8]; u32 arena_last[8], n_arenas, arena_at;   // the arena tables are written into, of up to 8 (the last batch that read each)
  struct Query *counting[16]; u32 n_counting;   // occlusion queries begun and not ended: each batch begins them again
  // a deferred context: what it records, and the memory its Map with DISCARD gave each subresource in this list
  u8 deferred; u32 flags; Rec rec; struct { Res *r; u32 sub; void *p; } *maps; u32 n_maps, cap_maps;
} Ctx;
static Dev11 *the_device; static Ctx *the_ctx;
#define ARENA_BYTES (4u << 20)

// the back end has read the ring up to `at` (where its head was when something was sent). Positions are u32 and wrap;
// what it has not read is at most the ring's size ahead of its tail, so any other position is behind it. (A signed
// difference said "not yet" of a position more than 2 GiB behind: textures go through the ring, BioShock Remastered
// sends 4 GB of them in its first 1,400 frames, and from then on no slot let go came back.)
static int ring_passed(u32 at) { return at - __atomic_load_n(&ring[GPU_H_TAIL], __ATOMIC_ACQUIRE) - 1u >= GPU_RING_BYTES; }
// and what the records up to `at` ask of guest memory is there (at most the ring's size behind the tail)
static int ring_settled(u32 at) { return rt_gpu_settled_past(at); }
// slots of the GPU's view: a batch is the words between two flushes. Batches run in order: one known run, the
// batches before it too (`done`, kept at each flush, so that no position is compared once 4 GiB of the ring are past)
static int batch_busy(Ctx *x, u32 b) {
  if (!b || !x) return 0;
  if (b == x->batch) return 1;
  if (x->batch - b >= 4096 || (s32)(b - x->done) <= 0) return 0;
  if (!ring_passed(x->batch_head[b & 4095])) return 1;
  x->done = b; return 0;
}
// A query's answer is there when the words of its batch up to its End, and all the batches before, are settled: counts
// are read back from the GPU after their work has run. Every kind of query waits for that, so none is answered before
// one that ended earlier. A back end that sends a long batch in parts says how far the parts' answers are written by a
// place inside the batch's record (GPU_H_SETTLED): what a batch asks early is there before its last part has run. (It
// was there only with the whole batch. Gothic 1 Remake asks for 880 counts a quarter into a frame's batch and waits
// for them at the start of its next frame: it waited for the rest of the frame's work as well.)
// An event query is the one kind that waits for all of its batch (Context_End): a program takes it as a fence, and
// once it is done writes the buffers used before it without waiting (Map with D3D11_MAP_FLAG_DO_NOT_WAIT), which goes
// by the batch being read (slot_busy). So in a batch sent in parts a count ended after an event can be there before it
// k: the batch's words up to the answer's record and with it; ~0u: all of them
static u32 answer_at(Ctx *x, u32 b, u32 k) { return k == ~0u ? x->batch_head[b & 4095] : x->batch_at[b & 4095] + 4 * k; }   // (the ring's place that is settled then; b: a batch sent)
static int answer_due(Ctx *x, u32 b, u32 k) {
  if (!b || !x) return 0;
  if (b == x->batch) return 1;
  if ((s32)(b - x->settled) <= 0) return 0;
  if (ring_settled(x->batch_head[b & 4095])) { x->settled = b; return 0; }
  return k == ~0u || !ring_settled(answer_at(x, b, k));
}
static void send_ended(void);
static void ctx_flush(Ctx *x) {
  if (x && x->words.n) {
    words_send(x->words.w, x->words.n);
    x->batch_head[x->batch & 4095] = __atomic_load_n(&ring[GPU_H_HEAD], __ATOMIC_ACQUIRE);
    // (the record ends with the batch's words. Another thread's record between the two calls makes both places later:
    // an answer is then asked for later, never sooner)
    x->batch_at[x->batch & 4095] = x->batch_head[x->batch & 4095] - 4 * x->words.n;
    __atomic_fetch_add(&ring[GPU_H_SUBMITTED], 1, __ATOMIC_RELAXED);
    x->batch++; x->words.n = 0; x->fresh = 1;
    while (x->settled + 1 < x->batch && ring_settled(x->batch_head[(x->settled + 1) & 4095])) x->settled++;
    if (x->batch - x->settled >= 4096) { rt_gpu_drain(); x->settled = x->done = x->batch - 1; }   // (where the heads of batches still to run are kept is full)
    while (x->done + 1 < x->batch && ring_passed(x->batch_head[(x->done + 1) & 4095])) x->done++;
  }
  send_ended();
}
// everything sent so far has run (and what it wrote of guest memory is there)
static u64 waits, write_waits;   // (SW_D3D11_STATS) the context waited for the GPU; to write a buffer
static void ctx_finish(Ctx *x) { ctx_flush(x); rt_gpu_drain(); waits++; }
static u32 *emit(Ctx *x, u32 op, u32 n) { return words_emit(&x->words, op, n); }
// A staging buffer the CPU reads (GPU_RESOURCE_READ_LATE): what the GPU writes to it comes into guest memory after the
// back end has read on, so the CPU may touch its bytes only when the batch that used it last is settled, not when it is
// read. Any other buffer's bytes are there once its batch is read
static int read_late(Res *r) { return r->dim == 0 && r->usage == 3 && r->cpu & 0x20000; }
// the batch that used the slot last (0: none). One with no words yet is never sent: the one before it, then
static u32 slot_batch(Ctx *x, Res *r, u32 k) { u32 b = r->busy[k]; return x && b == x->batch && !x->words.n ? b - 1 : b; }
static int slot_busy(Ctx *x, Res *r, u32 k) { u32 b = slot_batch(x, r, k); return read_late(r) ? answer_due(x, b, ~0u) : batch_busy(x, b); }
// ... to read it only. What a copy wrote to a buffer the CPU reads is there once the batch's words up to that copy are
// settled, as a query's count is: late_use() after the copy's record keeps them. Any other use of the buffer since
// (use_buffer) leaves all of its batch to wait for
static void late_use(Ctx *x, Res *r) { if (r && read_late(r)) { r->late_b = x->batch; r->late_at = x->words.n; } }
static u32 slot_words(Res *r, u32 b) { return r->late_b == b ? r->late_at : ~0u; }
static int slot_due(Ctx *x, Res *r, u32 k) { u32 b = slot_batch(x, r, k); return read_late(r) ? answer_due(x, b, slot_words(r, b)) : batch_busy(x, b); }
// waits for that batch, and for no later one (read: for what a read of the slot needs of it, slot_due)
static void slot_wait(Ctx *x, Res *r, u32 k, int read) {
  if (slot_batch(x, r, k) == x->batch) ctx_flush(x);
  if (!(read ? slot_due(x, r, k) : slot_busy(x, r, k))) return;
  waits++; u32 b = slot_batch(x, r, k), at = answer_at(x, b, read ? slot_words(r, b) : ~0u);
  while (read ? slot_due(x, r, k) : slot_busy(x, r, k)) if (read_late(r)) rt_gpu_wait_settled(at); else rt_gpu_wait_read(at);
}
static void wait_write(Ctx *x, Res *r, u32 k) { write_waits++; slot_wait(x, r, k, 0); }   // (to write the buffer's slot k)

// ---- references, and the end of objects ----
typedef struct Dead { void *p; u32 frame; struct Dead *next; } Dead;
static Dead *dead;
static void bury(void *p) { if (!p) return; Dead *d = malloc(sizeof *d); d->p = p; d->frame = frames; pthread_mutex_lock(&d11_lock); d->next = dead; dead = d; pthread_mutex_unlock(&d11_lock); }
static void free_buried(void) { // memory the GPU cannot read any more: two presents shown since
  u32 shown = rt_gpu_ring ? __atomic_load_n(&ring[GPU_H_PRESENTS], __ATOMIC_ACQUIRE) : 0;
  pthread_mutex_lock(&d11_lock);
  for (Dead **pd = &dead; *pd;) { Dead *d = *pd; if (shown > d->frame + 1) { *pd = d->next; free(d->p); free(d); } else pd = &d->next; }
  pthread_mutex_unlock(&d11_lock);
}
// An object ends on whichever thread lets go of it last; the immediate context's words are the thread's that draws
// with it. A resource's end goes on the ring after the words that may still use it, at the context's next flush (a
// present flushes): ended. (It flushed the context from the thread that let go: a draw being said on the other one
// then lost its pipeline state and tables to the batch before, and the back end skipped it)
static u32 *ended, n_ended, cap_ended;   // (resources' ids; under d11_lock)
static void end_after_words(u32 id) {
  pthread_mutex_lock(&d11_lock);
  if (n_ended == cap_ended) { cap_ended = cap_ended ? 2 * cap_ended : 256; ended = realloc(ended, 4ull * cap_ended); }
  ended[n_ended++] = id;
  pthread_mutex_unlock(&d11_lock);
}
static void send_ended(void) {
  if (!__atomic_load_n(&n_ended, __ATOMIC_RELAXED)) return;
  pthread_mutex_lock(&d11_lock);
  for (u32 i = 0; i < n_ended; i++) rec_words(GPU_R_DESTROY, &ended[i], 1);
  n_ended = 0;
  pthread_mutex_unlock(&d11_lock);
}
static void ref(D11 *o) { if (o) __atomic_fetch_add(&o->refs, 1, __ATOMIC_RELAXED); }
static void destroy(D11 *o);
static s32 unref(D11 *o) {
  if (!o) return 0;
  s32 r = __atomic_sub_fetch(&o->refs, 1, __ATOMIC_ACQ_REL);
  if (r == 0) destroy(o);
  return r < 0 ? 0 : r;
}
static void let_go(D11 *o);   // a command list's or a deferred context's (below)
static void slot_gone(struct Res *r); static void own_less(u64 n); static void state_gone(State *s); static void answer_gone(u32 a);
// Private data: what an app keeps with an object under a GUID of its own, bytes or an interface, which holds a reference until
// it is replaced or the object goes (Metro Exodus keeps a texture's staging copy so). An object of ours is let go at
// once; another's Release is the app's code, called at the next call that can (foreign_release)
typedef struct Private { struct Private *next; const void *of; u8 guid[16]; u32 size; int is_iface; u64 iface; u8 bytes[]; } Private;
static Private *privates[1024]; static u32 n_privates; static u64 *foreign; static u32 n_foreign;
static pthread_mutex_t private_lock = PTHREAD_MUTEX_INITIALIZER;
static Private **private_bucket(const void *o) { u64 a = (uptr)o; return &privates[(a >> 4 ^ a >> 14) & 1023]; }
static void private_free(Private *p) {   // out of the list, the lock not held
  if (p->is_iface && p->iface) {
    D11 *held = obj(p->iface);
    if (held) unref(held);
    else { pthread_mutex_lock(&private_lock); foreign = realloc(foreign, 8 * (n_foreign + 1)); foreign[n_foreign++] = p->iface; pthread_mutex_unlock(&private_lock); }
  }
  free(p);
}
static void foreign_release(Cpu *c) {
  while (__atomic_load_n(&n_foreign, __ATOMIC_RELAXED)) {
    pthread_mutex_lock(&private_lock); u64 i = n_foreign ? foreign[--n_foreign] : 0; pthread_mutex_unlock(&private_lock);
    if (i) rt_guest_call(c, MP(MP(i) + 2 * PTR_SIZE), i, 0, 0, 0);
  }
}
static void privates_gone(const void *o) {   // the object ends
  if (!__atomic_load_n(&n_privates, __ATOMIC_RELAXED)) return;
  for (;;) {
    pthread_mutex_lock(&private_lock);
    Private **at = private_bucket(o); while (*at && (*at)->of != o) at = &(*at)->next;
    Private *p = *at; if (p) { *at = p->next; n_privates--; }
    pthread_mutex_unlock(&private_lock);
    if (!p) return;
    private_free(p);
  }
}
static void private_set(Cpu *c, int iface) {   // (GUID, size, bytes or null) or (GUID, interface or null): null takes it away
  u64 o = ARG(0), guid = ARG(1), data = iface ? ARG(2) : ARG(3); u32 size = iface ? PTR_SIZE : (u32)ARG(2);
  if (!guid || (!iface && data && !size)) { RET(E_INVALIDARG); return; }
  Private *p = 0;
  if (data) {
    p = calloc(1, sizeof *p + (iface ? 0 : size)); p->of = GP(o); memcpy(p->guid, (void *)GP(guid), 16); p->size = size; p->is_iface = iface;
    if (iface) { p->iface = data; D11 *held = obj(data); if (held) ref(held); else rt_guest_call(c, MP(MP(data) + PTR_SIZE), data, 0, 0, 0); }
    else memcpy(p->bytes, (void *)GP(data), size);
  }
  u8 g[16]; memcpy(g, (void *)GP(guid), 16);
  pthread_mutex_lock(&private_lock);
  Private **at = private_bucket(GP(o)); while (*at && ((*at)->of != GP(o) || memcmp((*at)->guid, g, 16))) at = &(*at)->next;
  Private *old = *at; if (old) { *at = old->next; n_privates--; }
  if (p) { Private **head = private_bucket(GP(o)); p->next = *head; *head = p; n_privates++; }
  pthread_mutex_unlock(&private_lock);
  if (old) private_free(old);
  foreign_release(c); RET(!data && !old ? 1 : S_OK);   // S_FALSE: there was nothing to take away
}
static void private_get(Cpu *c) {   // (GUID, &size, bytes or null): an interface comes with a reference
  u64 o = ARG(0), guid = ARG(1), size = ARG(2), out = ARG(3); if (!guid || !size) { RET(E_INVALIDARG); return; }
  u8 g[16]; memcpy(g, (void *)GP(guid), 16); u32 room = M32(size), hr = DXGI_ERROR_NOT_FOUND, n = 0; u64 other = 0;
  pthread_mutex_lock(&private_lock);
  Private *p = *private_bucket(GP(o)); while (p && (p->of != GP(o) || memcmp(p->guid, g, 16))) p = p->next;
  if (p) {
    n = p->size; hr = !out || room >= n ? S_OK : 0x887A0003u;   // DXGI_ERROR_MORE_DATA
    if (out && hr == S_OK) { if (p->is_iface) { MP(out) = p->iface; D11 *held = obj(p->iface); if (held) ref(held); else other = p->iface; } else memcpy((void *)GP(out), p->bytes, n); }
  }
  pthread_mutex_unlock(&private_lock);
  if (other) rt_guest_call(c, MP(MP(other) + PTR_SIZE), other, 0, 0, 0);
  M32(size) = n; RET(hr);
}
static void destroy(D11 *o) {
  if (o->kind != K_DEVICE && !(o->kind == K_CONTEXT && !((Ctx *)o)->deferred)) privates_gone(o);
  if (o->kind == K_CMDLIST || (o->kind == K_CONTEXT && ((Ctx *)o)->deferred)) { o->magic = 0; let_go(o); bury(o); return; }   // (no words use them)
  if (o->kind == K_DEVICE || o->kind == K_CONTEXT) { o->refs = 1; return; } // kept: one device for the process
  o->magic = 0;
  if (o->kind >= K_BUFFER && o->kind <= K_TEX3D) {
    Res *r = (Res *)o;
    if (r->dim || (!r->pooled && r->mem)) end_after_words(o->id);   // (a buffer with no memory yet is not on the ring)
    if (r->pooled) slot_gone(r); else if (r->mem) { bury((void *)(uptr)r->mem); own_less((u64)r->slot_bytes * r->slots); own_count(r, -1); }
    if (r->init) { bury(r->init); mem_add(&mem.init, -(s64)r->bytes); }
    if (r->dim) { mem_add(&mem.tex, -(s64)tex_bytes(r)); mem_add(&mem.n_tex, -1); }
    if (r->maps) { mem_add(&mem.maps[r->usage == 3 ? 0 : 1], -(s64)maps_bytes(r)); for (u32 i = 0; i < r->mips * (r->dim == 3 ? 1 : r->depth); i++) if (r->maps[i]) bury((void *)(uptr)r->maps[i]); bury(r->maps); }
    bury(r->busy); bury(r->held); bury(r->reads);
  } else if (o->kind >= K_SRV && o->kind <= K_UAV) unref(&((View *)o)->res->o);
  else if (o->kind >= K_VS && o->kind <= K_CS) { bury(((Shader *)o)->code); mem_add(&mem.shaders, -(s64)((Shader *)o)->size); mem_add(&mem.n_shaders, -1); }
  else if (o->kind == K_IL) { bury(((Layout *)o)->elems); mem_add(&mem.layouts, -(s64)((Layout *)o)->bytes); }
  else if (o->kind >= K_BLEND && o->kind <= K_SAMPLER) state_gone((State *)o);
  else if (o->kind == K_QUERY && ((Query *)o)->answer) {
    Ctx *x = the_ctx; for (u32 i = 0; i < x->n_counting; i++) if (x->counting[i] == (Query *)o) { x->counting[i] = x->counting[--x->n_counting]; break; }
    answer_gone(((Query *)o)->answer);
  }
  bury(o);
}
// a binding slot of the context takes a reference to what it holds
static void hold(void *slot, void *v) { D11 **s = slot, *o = v; if (*s == o) return; ref(o); D11 *old = *s; *s = o; unref(old); }

IMP(d3d11, Child_QueryInterface) {
  D11 *o = obj(ARG(0));
  if (o && has_iid((int)o->kind, ARG(1))) { ref(o); MP(ARG(2)) = ARG(0); RET(S_OK); return; }
  // a resource is an IDXGIResource / IDXGISurface for the apps that ask; a view or state is only itself
  if (rt_trace) { u8 *g = (u8 *)GP(ARG(1)); rt_log("d3d11: %s QueryInterface %02x%02x%02x%02x-...: no", o ? kind_name[o->kind] : "?", g[3], g[2], g[1], g[0]); }
  if (ARG(2)) MP(ARG(2)) = 0;
  RET(E_NOINTERFACE);
}
IMP(d3d11, Child_AddRef) { D11 *o = obj(ARG(0)); if (o) ref(o); RET(o ? o->refs : 1); }
IMP(d3d11, Child_Release) { s32 left = unref(obj(ARG(0))); if (n_foreign) foreign_release(c); RET(left); }
IMP(d3d11, Child_GetDevice) { if (ARG(1)) { ref(&the_device->o); MP(ARG(1)) = (uptr)the_device; } }
IMP(d3d11, Child_GetPrivateData) { private_get(c); }
IMP(d3d11, Child_SetPrivateData) { private_set(c, 0); }
IMP(d3d11, Child_SetPrivateDataInterface) { private_set(c, 1); }
IMP(d3d11, Device_GetPrivateData) { private_get(c); }
IMP(d3d11, Device_SetPrivateData) { private_set(c, 0); }
IMP(d3d11, Device_SetPrivateDataInterface) { private_set(c, 1); }

// ---- formats ----
// bytes of a texel (of a 4 x 4 block for the compressed formats, *block = 4)
static u32 fmt_bytes(u32 f, u32 *block) {
  *block = 1;
  switch (f) {
  case 1: case 2: case 3: case 4: return 16;
  case 5: case 6: case 7: case 8: return 12;
  case 9: case 10: case 11: case 12: case 13: case 14: case 15: case 16: case 17: case 18: case 19: case 20: case 21: case 22: return 8;
  case 70: case 71: case 72: case 79: case 80: case 81: *block = 4; return 8;
  case 73: case 74: case 75: case 76: case 77: case 78: case 82: case 83: case 84: case 94: case 95: case 96: case 97: case 98: case 99: *block = 4; return 16;
  case 48: case 49: case 50: case 51: case 52: case 53: case 54: case 55: case 56: case 57: case 58: case 59: case 85: case 86: case 115: return 2;
  case 60: case 61: case 62: case 63: case 64: case 65: return 1;
  default: return 4;
  }
}

// ---- device creation ----
static Ctx *make_context(void); static void stats_start(void);
static Dev11 *make_device(u32 level, u32 flags) {
  if (!the_device) {
    the_device = obj_new(K_DEVICE, sizeof(Dev11)); the_device->level = level; the_device->flags = flags;
    the_ctx = make_context();
    rt_log("d3d11: device created, feature level %x", level);
    stats_start();
  }
  return the_device;
}
// the feature level asked for: the first of the list we have (11.1 and below), or 11.0 without a list
static int pick_level(u64 levels, u32 n, u32 *out) {
  if (!levels || !n) { *out = 0xb000; return 1; }
  for (u32 i = 0; i < n; i++) { u32 l = M32(levels + 4 * i); if (l <= 0xb100 && l >= 0x9100) { *out = l; return 1; } }
  return 0;
}
static u32 create_device(u64 levels, u32 n, u32 flags, u64 ppdev, u64 plevel, u64 ppctx) {
  u32 level; if (!pick_level(levels, n, &level)) return E_INVALIDARG;
  Dev11 *d = make_device(level, flags);
  if (plevel) M32(plevel) = d->level;
  if (ppdev) { ref(&d->o); MP(ppdev) = (uptr)d; }
  if (ppctx) { ref(&the_ctx->o); MP(ppctx) = (uptr)the_ctx; }
  return ppdev ? S_OK : S_FALSE;
}
// (adapter, driver type, software, flags, levels, level count, SDK version, &device, &level, &context)
IMP(d3d11, D3D11CreateDevice) { RET(create_device(ARG(4), (u32)ARG(5), (u32)ARG(3), ARG(7), ARG(8), ARG(9))); }
u64 rt_dxgi_swapchain_d3d11(Cpu *c, u64 device, u64 desc);   // dxgi_swapchain.c
// (adapter, driver type, software, flags, levels, level count, SDK version, swap chain desc, &swap chain, &device, &level, &context)
IMP(d3d11, D3D11CreateDeviceAndSwapChain) {
  u32 hr = create_device(ARG(4), (u32)ARG(5), (u32)ARG(3), ARG(9), ARG(10), ARG(11));
  if (hr & 0x80000000u) { RET(hr); return; }
  if (ARG(8)) { if (!ARG(7)) { RET(E_INVALIDARG); return; } MP(ARG(8)) = rt_dxgi_swapchain_d3d11(c, (uptr)the_device, ARG(7)); }
  RET(hr);
}
int rt_d3d11_is_device(u64 p) { D11 *o = obj(p); return o && o->kind == K_DEVICE; }
static int is_device_iid(u64 riid) { return has_iid(K_DEVICE, riid); }
extern int (*rt_dxgi_device_iid_hook)(u64 riid); // dxgi.c: IDXGIDevice::QueryInterface back to the device
IMP(d3d11, Device_QueryInterface) {
  u64 riid = ARG(1), ppv = ARG(2); if (!ppv) { RET(E_POINTER); return; }
  if (has_iid(K_DEVICE, riid)) { ref(&the_device->o); MP(ppv) = ARG(0); RET(S_OK); return; }
  // IDXGIDevice, IDXGIDevice1 to 4: the display side of the device (dxgi.c)
  if (iid_is(riid, "54ec77fa-1377-44e6-8c32-88fd5f44c84c") || iid_is(riid, "77db970f-6276-48ba-ba28-070143b4392c") || iid_is(riid, "05008617-fbfd-4051-a790-144884b4f6a9")
      || iid_is(riid, "6007896c-3244-4afd-bf18-a6d3beda5023") || iid_is(riid, "95b4f95f-d8da-4ca4-9ee6-3b76d5968a10")) {
    rt_dxgi_device_iid_hook = is_device_iid; MP(ppv) = rt_dxgi_device(ARG(0)); RET(S_OK); return;
  }
  if (rt_trace) { u8 *g = (u8 *)GP(riid); rt_log("d3d11: Device QueryInterface %02x%02x%02x%02x-...: no", g[3], g[2], g[1], g[0]); }
  MP(ppv) = 0; RET(E_NOINTERFACE);
}
IMP(d3d11, Device_AddRef) { RET(++the_device->o.refs); }
IMP(d3d11, Device_Release) { RET(the_device->o.refs > 1 ? --the_device->o.refs : 1); }
IMP(d3d11, Device_GetFeatureLevel) { RET(the_device->level); }
IMP(d3d11, Device_GetCreationFlags) { RET(the_device->flags); }
IMP(d3d11, Device_GetDeviceRemovedReason) { RET(S_OK); }
IMP(d3d11, Device_SetExceptionMode) { RET(S_OK); }
IMP(d3d11, Device_GetExceptionMode) { RET(0); }
static void give_context(u64 pp) { if (pp) { ref(&the_ctx->o); MP(pp) = (uptr)the_ctx; } }
IMP(d3d11, Device_GetImmediateContext) { give_context(ARG(1)); }
IMP(d3d11, Device_GetImmediateContext1) { give_context(ARG(1)); }
IMP(d3d11, Device_GetImmediateContext2) { give_context(ARG(1)); }
IMP(d3d11, Device_GetImmediateContext3) { give_context(ARG(1)); }
// (flags, &context): a deferred context, which any thread may record on (below)
static Ctx *make_deferred(u32 flags);
static void create_deferred(Cpu *c) { if (!ARG(2)) { RET(E_INVALIDARG); return; } MP(ARG(2)) = (uptr)make_deferred((u32)ARG(1)); RET(S_OK); }
IMP(d3d11, Device_CreateDeferredContext) { create_deferred(c); }
IMP(d3d11, Device_CreateDeferredContext1) { create_deferred(c); }
IMP(d3d11, Device_CreateDeferredContext2) { create_deferred(c); }
IMP(d3d11, Device_CreateDeferredContext3) { create_deferred(c); }
// (format, &support): every usage of every format, as a GPU of feature level 11.1 has for the common ones
IMP(d3d11, Device_CheckFormatSupport) { u32 f = (u32)ARG(1); if (!ARG(2)) { RET(E_INVALIDARG); return; } M32(ARG(2)) = f ? 0x0FFFFFFFu : 0; RET(f ? S_OK : E_INVALIDARG); }
// (format, samples, &levels): one level for 1 and 4 samples (WebGPU's), none for others or a compressed format
static u32 ms_levels(u32 f, u32 n) { u32 block; fmt_bytes(f, &block); return f && block == 1 && (n == 1 || n == 4) ? 1 : 0; }
IMP(d3d11, Device_CheckMultisampleQualityLevels) { if (ARG(3)) M32(ARG(3)) = ms_levels((u32)ARG(1), (u32)ARG(2)); RET(S_OK); }
IMP(d3d11, Device_CheckMultisampleQualityLevels1) { if (ARG(4)) M32(ARG(4)) = ms_levels((u32)ARG(1), (u32)ARG(2)); RET(S_OK); }
// (feature, data, size): threading {concurrent creates, command lists}, the rest answered with zeros (nothing optional)
IMP(d3d11, Device_CheckFeatureSupport) {
  u32 f = (u32)ARG(1); u64 p = ARG(2), n = (u32)ARG(3);
  if (!p) { RET(E_INVALIDARG); return; }
  // {format, &support}: the format is the app's question and stays. FORMAT_SUPPORT is CheckFormatSupport's answer.
  // FORMAT_SUPPORT2: a colour format's typed stores; loads and atomics of the three 32-bit formats every WebGPU device
  // has them for (backend.js STORAGE_RW), as D3D11_OPTIONS2 says no to typed loads of more
  if (f == 2 || f == 3) {
    if (n < 8) { RET(E_INVALIDARG); return; }
    u32 fmt = M32(p), block, bytes = fmt_bytes(fmt, &block);
    if (f == 2) M32(p + 4) = fmt ? 0x0FFFFFFFu : 0;
    else {
      int depth = fmt == 20 || fmt == 40 || fmt == 45 || fmt == 55;
      u32 s = bytes && block == 1 && !depth ? 0x80 : 0;                 // UAV_TYPED_STORE
      if (fmt == 41) s |= 0x48;                                         // R32_FLOAT: UAV_TYPED_LOAD, ATOMIC_EXCHANGE
      if (fmt == 42 || fmt == 43) s |= 0x4F | (fmt == 42 ? 0x20 : 0x10);  // R32_UINT, R32_SINT: every atomic, min and max of its sign
      M32(p + 4) = s;
    }
    RET(fmt ? S_OK : E_INVALIDARG); return;
  }
  memset((void *)GP(p), 0, n);
  if (f == 0 && n >= 8) M32(p) = 1;                         // D3D11_FEATURE_THREADING: concurrent creates; no driver command lists
  if (f == 4 && n >= 4) M32(p) = 1;                         // D3D10_X_HARDWARE_OPTIONS: compute shaders on 4.x
  if (f == 15 && n >= 4) M32(p) = 1;                        // D3D11_OPTIONS3: a vertex shader may choose the target's layer (docs/spec/shaders.md#a-layer-of-the-target)
  RET(S_OK);
}
IMP(d3d11, Device_CheckCounterInfo) { if (ARG(1)) memset((void *)GP(ARG(1)), 0, 12); }
// no counters (CheckCounterInfo says none of the device's own): CheckCounter's description is not one, CreateCounter's
// counter is not supported
IMP(d3d11, Device_CheckCounter) { RET(E_INVALIDARG); }
IMP(d3d11, Device_CreateCounter) { if (ARG(2)) MP(ARG(2)) = 0; RET(0x887A0004u); } // DXGI_ERROR_UNSUPPORTED
// (event, &cookie): the device is never removed, so the event is never set
IMP(d3d11, Device_RegisterDeviceRemovedEvent) { if (ARG(2)) M32(ARG(2)) = 0; RET(S_OK); }
IMP(d3d11, Device_UnregisterDeviceRemoved) {}
// what is shared with another process or device, fences, class instances and saved context states are not made: the
// call fails (E_NOTIMPL, the object null), said once for each, as the refused shader stages are
static void refuse(Cpu *c, const char *what, u64 out) {
  static const char *told[16]; static int n;
  int seen = 0; for (int i = 0; i < n; i++) if (told[i] == what) seen = 1;
  if (!seen) { if (n < 16) told[n++] = what; rt_log("d3d11: %s: E_NOTIMPL", what); }
  if (out) MP(out) = 0;
  RET(0x80004001u);
}
IMP(d3d11, Device_OpenSharedResource) { refuse(c, "OpenSharedResource", ARG(3)); }        // (handle, riid, &resource)
IMP(d3d11, Device_OpenSharedResource1) { refuse(c, "OpenSharedResource1", ARG(3)); }
IMP(d3d11, Device_OpenSharedResourceByName) { refuse(c, "OpenSharedResourceByName", ARG(4)); } // (name, access, riid, &resource)
IMP(d3d11, Device_OpenSharedFence) { refuse(c, "OpenSharedFence", ARG(3)); }
IMP(d3d11, Device_CreateFence) { refuse(c, "CreateFence", ARG(PTR_SIZE == 4 ? 5 : 4)); }   // (value: 64 bits, two of a 32-bit guest's arguments; flags, riid, &fence)
IMP(d3d11, Device_CreateDeviceContextState) { refuse(c, "CreateDeviceContextState", ARG(7)); } // (flags, levels, count, SDK, riid, &level, &state)
IMP(d3d11, ClassLinkage_GetClassInstance) { refuse(c, "GetClassInstance", ARG(3)); }       // (name, index, &instance)
IMP(d3d11, ClassLinkage_CreateClassInstance) { refuse(c, "CreateClassInstance", ARG(6)); } // (type, 4 offsets, &instance)
IMP(d3d11, CommandList_GetContextFlags) { CmdList *l = (CmdList *)obj(ARG(0)); RET(l && l->o.kind == K_CMDLIST ? l->flags : 0); }

// ---- resources ----
// A buffer whose writes the CPU makes are all reported (GPU_RESOURCE_REPORTED): all but a staging one (usage 3),
// whose bytes the back end takes from guest memory each time work reads them. One the app cannot read (no
// D3D11_CPU_ACCESS_READ: GPU_RESOURCE_WRITE_ONLY) keeps what the GPU writes to it on the GPU; a dynamic one (usage 2)
// is not written by the GPU (no copy, view or target writes it), so it is not one: the back end may then compare a
// large range of it with what it sent, page by page, and send only the pages the app changed
static u64 own_bytes, own_most;   // (SW_D3D11_STATS) guest memory buffers have of their own: now, at most
static void res_record(Res *r);
static int reported(Res *r) { return r->dim == 0 && r->usage != 3; }
static int write_only(Res *r) { return r->dim == 0 && !(r->cpu & 0x20000) && r->usage != 2; }
static void res_record(Res *r) {
  u32 dim = r->dim == 0 ? 0 : r->dim;   // the ring's: 0 buffer, 1 tex1d, 2 tex2d, 3 tex3d
  u32 flags = (r->bind & 0x20 ? 1 : 0) | (r->bind & 0x40 ? 2 : 0) | (r->bind & 0x80 ? 4 : 0) | (r->dim == 0 && (r->bind & 4) ? GPU_RESOURCE_CBV_TAIL : 0)
    | (write_only(r) ? GPU_RESOURCE_WRITE_ONLY : 0) | (reported(r) ? GPU_RESOURCE_REPORTED : 0) | (read_late(r) ? GPU_RESOURCE_READ_LATE : 0);
  u64 size = r->dim == 0 ? (u64)r->slot_bytes * r->slots : r->width;
  u32 w[15] = {r->o.id, dim, r->format, (u32)size, (u32)(size >> 32), r->height, r->depth, r->mips, r->samples, flags, r->dim == 0 ? 2 : 1, (u32)r->mem, (u32)r->mem, (u32)(r->mem >> 32), (u32)(r->mem >> 32)};
  rec_words(GPU_R_RESOURCE, w, 15);
}
// (a constant buffer view may read 64 KiB from where it begins: GPU_RESOURCE_CBV_TAIL, a constant buffer's only)
static void res_ready(Res *r);
static u64 slot_va(Res *r) { if (!r->mem) res_ready(r); return r->mem + (u64)r->cur * r->slot_bytes; }

// ---- slots from the slabs: constant buffers', dynamic vertex and index buffers' ----
// A constant buffer of up to 64 KiB, and a dynamic vertex or index buffer of up to 4 MiB with no view, has no memory
// of its own (nor have some others, in_slabs): its slot is cut from a slab, 4 MiB of guest memory that is one buffer to the back end (with the 64 KiB
// a constant buffer view may read past a slot), shared by the buffers of a kind (0: the GPU's writes stay on the GPU,
// GPU_RESOURCE_WRITE_ONLY: default and immutable constant buffers; 1: dynamic buffers). It gets a slot when it is
// first written or bound, and a new one when the CPU writes all of it while the GPU may still read the one it has
// (Map with DISCARD; UpdateSubresource): the old one is let go, and given to a buffer of its size again once the batch
// that last used it has run. A buffer then costs its size while it is used, the CPU does not wait for the GPU to write
// one, and the back end has a few large buffers rather than one a buffer: BioShock Remastered makes 50,176 constant
// buffers and writes 9,728 of them, up to 56 times a frame, and 1,363 dynamic vertex and index buffers, 81 MiB (before,
// each had up to 1,024 slots of its own, up to 1 MiB, and a constant buffer 64 KiB more on the GPU: the 32-bit game ran
// out of memory at its 3,685th constant buffer, and its dynamic buffers took 1,245 MiB). A slot taken again is
// reported whole before it is read (buffer_home).
// The slabs of slots of up to 64 KiB grow, each half of what its kind has so far, up to SLAB_MOST: a draw's bind group
// names the buffers its constants are in, and Shadow of the Tomb Raider's, over dozens of slabs, came in ever new sets of
// them (245 groups made a frame).
// Slots of a size are cut a run at a time: RUN of them, 64 KiB at most, whose memory is touched then. The slots of a run
// are given in order, and a run comes to the end of its size's line again when half of its slots are free: so what the
// draws of a frame write lies side by side, and goes to the GPU in few writes. (Given from a stack of free slots, the
// newest first, a frame of Shadow of the Tomb Raider took 3,263 writes; in order, 1,269.) A line is empty when no run
// of the size has half of its slots free, so fewer than half are when a new run is cut.
#define SLAB_BYTES (4u << 20)
#define SLAB_MOST (32u << 20)
#define RUN 64u
#define SLOT_MAX 65536u                                   // slots of 256-byte multiples up to here (classes 0 to 255)
#define POOL_MAX SLAB_BYTES                               // then of 16 KiB multiples, up to a slab (classes 256 to 507)
#define N_CLS (SLOT_MAX / 256 + (POOL_MAX - SLOT_MAX) / 16384)
static u32 pool_cls(u32 bytes) { return bytes <= SLOT_MAX ? bytes / 256 - 1 : SLOT_MAX / 256 + (bytes - SLOT_MAX) / 16384 - 1; }
typedef struct { u64 va; u32 slab, run; } Slot;
typedef struct { u64 va, free; u32 slab; u8 n, in_line; } Run;   // n slots side by side; free: a bit for each free one; in_line: some are, and its size's line has it
typedef struct { u32 *run, first, n, cap; } Line;
static struct {
  struct { u32 id; u64 mem; } *slab; u32 n_slab, cap_slab; u64 bytes;
  u32 cut[2][2], cap[2]; u64 at[2][2], end[2][2];          // each kind's slab being cut for slots of up to 64 KiB and for larger ones, where and up to where (0: none); cap: the bytes of a kind's slabs for slots of up to 64 KiB
  Run *run; u32 n_run, cap_run; Line line[2][N_CLS]; u32 n_free;
  struct { Slot s; u32 batch; u16 cls; u8 kind, moved; } *gone; u32 g0, gn, gcap;   // slots let go while the GPU may read them, oldest first (moved: a moved buffer's)
  u32 in_use, made, made_dyn, slotted, moved;              // slots held now; buffers made with slots from the slabs (dynamic vertex and index buffers among them), given a slot, moved to the slabs since (move_to_slabs)
  u64 moved_gone;                                          // bytes of the moved buffers' slots in `gone`
  pthread_mutex_t lock;
} pool = {.lock = PTHREAD_MUTEX_INITIALIZER};
static u32 pool_kind(Res *r) { return write_only(r) ? 0 : 1; }
static void line_add(Line *l, u32 run) {
  if (l->n == l->cap) {   // (a ring that grows: its entries in order from 0)
    u32 cap = l->cap ? 2 * l->cap : 8, *q = malloc(cap * sizeof *q);
    for (u32 i = 0; i < l->n; i++) q[i] = l->run[(l->first + i) % l->cap];
    free(l->run); l->run = q; l->cap = cap; l->first = 0;
  }
  l->run[(l->first + l->n++) % l->cap] = run; pool.run[run].in_line = 1;
}
static void slot_free(u32 kind, u32 cls, Slot s) {
  Run *u = &pool.run[s.run]; u->free |= 1ull << (u->n > 1 ? (s.va - u->va) / (256ull * (cls + 1)) : 0); pool.n_free++;   // (more than one: a class of up to 32 KiB)
  if (!u->in_line && 2 * (u32)__builtin_popcountll(u->free) >= u->n) line_add(&pool.line[kind][cls], s.run);
}
// (the context's thread) the slots let go whose batch has run are free again
static void pool_retire(Ctx *x) {
  while (pool.gn && !batch_busy(x, pool.gone[pool.g0].batch)) {
    if (pool.gone[pool.g0].moved) pool.moved_gone -= 256ull * (pool.gone[pool.g0].cls + 1);   // (a moved buffer's class is one of up to 64 KiB)
    slot_free(pool.gone[pool.g0].kind, pool.gone[pool.g0].cls, pool.gone[pool.g0].s);
    pool.g0 = (pool.g0 + 1) % pool.gcap; pool.gn--;
  }
}
// (the context's thread) a slot of `bytes` (a multiple of 256; above 64 KiB, of 16 KiB) for a buffer of `kind`
static Slot pool_take(Ctx *x, u32 kind, u32 bytes) {
  u32 cls = pool_cls(bytes), big = bytes > SLOT_MAX; Line *l = &pool.line[kind][cls];
  pthread_mutex_lock(&pool.lock);
  pool_retire(x);
  if (!l->n) {
    if (!pool.at[kind][big] || pool.at[kind][big] + bytes > pool.end[kind][big]) {
      u32 half = pool.cap[kind] / 2 & ~(SLAB_BYTES - 1), size = big || half < SLAB_BYTES ? SLAB_BYTES : half < SLAB_MOST ? half : SLAB_MOST; void *m = aligned_alloc(256, size);
      if (!m && size > SLAB_BYTES) m = aligned_alloc(256, size = SLAB_BYTES);
      if (!m) rt_fatal("d3d11: out of memory for buffers' slots (%llu MiB in slabs)", (unsigned long long)(pool.bytes >> 20));
      if (pool.n_slab == pool.cap_slab) { pool.cap_slab = pool.cap_slab ? 2 * pool.cap_slab : 16; pool.slab = realloc(pool.slab, pool.cap_slab * sizeof *pool.slab); }
      u32 id = new_id(), flags = GPU_RESOURCE_CBV_TAIL | GPU_RESOURCE_REPORTED | (kind == 0 ? GPU_RESOURCE_WRITE_ONLY : 0); u64 a = (uptr)m;
      pool.slab[pool.n_slab].id = id; pool.slab[pool.n_slab].mem = a; pool.cut[kind][big] = pool.n_slab++; pool.at[kind][big] = a; pool.end[kind][big] = a + size; pool.bytes += size;
      if (!big) pool.cap[kind] += size;
      u32 w[15] = {id, 0, 0, size, 0, 1, 1, 1, 1, flags, 2, (u32)a, (u32)a, (u32)(a >> 32), (u32)(a >> 32)};
      rec_words(GPU_R_RESOURCE, w, 15);
      if (rt_trace) rt_log("d3d11: slab %u of slots (kind %u, %u MiB), %u in all", id, kind, size >> 20, pool.n_slab);
    }
    u64 room = pool.end[kind][big] - pool.at[kind][big]; u32 n = big ? 1 : SLOT_MAX / bytes < RUN ? SLOT_MAX / bytes : RUN; if (n > room / bytes) n = (u32)(room / bytes);
    if (pool.n_run == pool.cap_run) { pool.cap_run = pool.cap_run ? 2 * pool.cap_run : 256; pool.run = realloc(pool.run, pool.cap_run * sizeof *pool.run); }
    pool.run[pool.n_run] = (Run){.va = pool.at[kind][big], .free = n < 64 ? (1ull << n) - 1 : ~0ull, .slab = pool.cut[kind][big], .n = (u8)n}; pool.at[kind][big] += (u64)n * bytes; pool.n_free += n;
    memset((void *)GP(pool.run[pool.n_run].va), 0, (size_t)n * bytes); line_add(l, pool.n_run++);
  }
  u32 k = l->run[l->first]; Run *u = &pool.run[k]; Slot s = {u->va + (u64)__builtin_ctzll(u->free) * bytes, u->slab, k};
  u->free &= u->free - 1; pool.n_free--;
  if (!u->free) { u->in_line = 0; l->first = (l->first + 1) % l->cap; l->n--; }
  pool.in_use++;
  pthread_mutex_unlock(&pool.lock);
  return s;
}
// a slot let go: free now if no batch the GPU may still run used it (`here`: on the context's thread, which can tell)
static void pool_give(Res *r, int here) {
  u32 kind = pool_kind(r), cls = pool_cls(r->slot_bytes), b = r->busy[0];
  pthread_mutex_lock(&pool.lock);
  pool.in_use--;
  Slot s = {r->mem, r->slab, r->run};
  if (!b || (here && !batch_busy(the_ctx, b))) slot_free(kind, cls, s);
  else {
    if (pool.gn == pool.gcap) {   // (the ring of slots let go grows: its entries in order from 0)
      u32 cap = pool.gcap ? 2 * pool.gcap : 256; void *g = malloc(cap * sizeof *pool.gone);
      for (u32 i = 0; i < pool.gn; i++) memcpy((char *)g + i * sizeof *pool.gone, &pool.gone[(pool.g0 + i) % pool.gcap], sizeof *pool.gone);
      free(pool.gone); pool.gone = g; pool.gcap = cap; pool.g0 = 0;
    }
    u32 i = (pool.g0 + pool.gn++) % pool.gcap; pool.gone[i].s = s; pool.gone[i].batch = b; pool.gone[i].cls = (u16)cls; pool.gone[i].kind = (u8)kind; pool.gone[i].moved = r->moved;
    if (r->moved) pool.moved_gone += r->slot_bytes;
  }
  pthread_mutex_unlock(&pool.lock);
}
static void slot_gone(Res *r) { if (r->mem) pool_give(r, 0); }
static void own_less(u64 n) { pthread_mutex_lock(&pool.lock); own_bytes -= n; pthread_mutex_unlock(&pool.lock); }
// where the buffer's current slot is to the back end: the resource that holds it, and the offset in it
static u64 slot_off(Res *r) { u64 va = slot_va(r); return va - (r->pooled ? pool.slab[r->slab].mem : r->mem); }
static u32 gpu_id(Res *r) { return r->pooled ? pool.slab[r->slab].id : r->o.id; }
static void buffer_home(Ctx *x, Res *r, u32 lo, u32 hi, int keep);
// the buffer gets its memory: one with slots from the slabs its first slot (its initial data, or zeros, reported); another its
// slots, and the back end the resource (GPU_R_RESOURCE)
static void res_ready(Res *r) {
  if (r->pooled) {
    Slot s = pool_take(the_ctx, pool_kind(r), r->slot_bytes); r->mem = s.va; r->slab = s.slab; r->run = s.run; r->busy[0] = 0; r->held[0] = 0; pool.slotted++;
    if (r->init) { memcpy((void *)GP(s.va), r->init, r->bytes); free(r->init); r->init = 0; mem_add(&mem.init, -(s64)r->bytes); } else memset((void *)GP(s.va), 0, r->bytes);
    buffer_home(the_ctx, r, 0, r->bytes, 0);
    return;
  }
  pthread_mutex_lock(&pool.lock);   // (a view may be made on another thread)
  if (!r->mem) {
    size_t n = (size_t)r->slot_bytes * r->slots; void *m = aligned_alloc(256, n);
    if (!m) rt_fatal("d3d11: out of memory for a buffer of %u bytes (%u slots)", r->bytes, r->slots);
    memset(m, 0, n); own_bytes += n; if (own_bytes > own_most) own_most = own_bytes;
    r->mem = (uptr)m; own_count(r, 1); res_record(r);
  }
  pthread_mutex_unlock(&pool.lock);
}
// Buffers shaders read (D3D11_BIND_SHADER_RESOURCE, typed, raw or structured; no unordered access), or that are vertices or
// indices, which have slots from the slabs too: dynamic ones of up to 64 KiB, and default and immutable ones of up to
// SMALL_MOST. Their views follow the slot (view_words). An engine makes such buffers anew each frame for its small
// meshes: Gothic 1 Remake's demo about 110 of 12 to 48 bytes, each a GPU buffer made and ended, and 4
// dynamic ones of 64 bytes that shaders read, each with 1,024 slots of its own, 256 KiB.
#define SMALL_MOST 4096u
static int in_slabs(Res *r) {
  if (!r->bind || r->bind & ~0xBu || r->misc & ~0x60u || r->cpu & 0x20000) return 0;   // (1 vertices, 2 indices, 8 shaders; 0x20 raw, 0x40 structured)
  return r->usage == 2 ? r->bind & 8 && r->slot_bytes <= SLOT_MAX : r->usage < 2 && r->slot_bytes <= SMALL_MOST;
}
// D3D11_BUFFER_DESC {bytes, usage, bind, cpu access, misc, stride}
IMP(d3d11, Device_CreateBuffer) { // (desc, initial data, &buffer)
  u64 d = ARG(1), init = ARG(2);
  if (!d || !M32(d)) { RET(E_INVALIDARG); return; }
  if (!ARG(3)) { RET(S_FALSE); return; }
  Res *r = obj_new(K_BUFFER, sizeof(Res));
  r->bytes = M32(d); r->usage = M32(d + 4); r->bind = M32(d + 8); r->cpu = M32(d + 12); r->misc = M32(d + 16); r->stride = M32(d + 20);
  r->format = 0; r->height = r->depth = r->mips = r->samples = 1; r->width = r->bytes;
  r->slot_bytes = (r->bytes + 255) & ~255u;
  if ((r->misc & 0x40) && r->stride) while (r->slot_bytes % r->stride) r->slot_bytes += 256; // a structured buffer's slots: whole elements
  int data = init && MP(init);
  // slots from the slabs: a constant buffer's; a dynamic vertex or index buffer's (no view, up to 4 MiB: in slots of
  // 16 KiB multiples above 64 KiB); that of one shaders read, or of a small one written once (in_slabs, above)
  int dyn = r->usage == 2 && !(r->bind & ~7u) && r->bytes <= POOL_MAX, read = in_slabs(r);
  if (r->usage == 2 && r->bind & 3) __atomic_fetch_add(&dvb.made, 1, __ATOMIC_RELAXED);
  r->pooled = read || (!r->misc && r->usage != 3 && ((r->bind == 4 && r->slot_bytes <= SLOT_MAX) || dyn)); r->moved = (u8)read;   // (moved: what it may hold of slots let go is limited, moved_room)
  if (r->pooled) {
    if (r->slot_bytes > SLOT_MAX) r->slot_bytes = (r->bytes + 16383) & ~16383u;
    r->slots = 1; r->busy = calloc(1, 4); r->held = calloc(1, 1); __atomic_fetch_add(&pool.made, 1, __ATOMIC_RELAXED); if (r->bind & 3) __atomic_fetch_add(&pool.made_dyn, 1, __ATOMIC_RELAXED);
    if (data) { r->init = malloc(r->bytes); memcpy(r->init, (void *)GP(MP(init)), r->bytes); mem_add(&mem.init, r->bytes); }
  } else {
    // the CPU writes it again while the GPU reads it: dynamic buffers by Map, a constant buffer of its own by UpdateSubresource
    // (another default buffer has one, and more from the first such write on: more_slots)
    int again = r->usage == 2 || (r->usage == 0 && (r->bind & 4)); u32 many = again ? (1u << 20) / r->slot_bytes : 1;
    r->slots = !again ? 1 : many < 2 ? 2 : many > 1024 ? 1024 : many;
    r->busy = calloc(r->slots, 4); r->held = calloc(r->slots, 1);
    if (data || r->usage == 1 || r->usage == 3) {   // (else its memory comes when it is first written or bound: res_ready)
      size_t n = (size_t)r->slot_bytes * r->slots;
      r->mem = (uptr)aligned_alloc(256, n);
      if (!r->mem) { free(r->busy); free(r->held); free(r); RET(E_OUTOFMEMORY); return; }
      memset((void *)GP(r->mem), 0, n);
      pthread_mutex_lock(&pool.lock); own_bytes += n; if (own_bytes > own_most) own_most = own_bytes; pthread_mutex_unlock(&pool.lock); own_count(r, 1);
      if (data) memcpy((void *)GP(r->mem), (void *)GP(MP(init)), r->bytes);
      res_record(r);
    }
  }
  if (rt_trace) rt_log("d3d11: buffer %u %u bytes usage %u bind 0x%x, %s", r->o.id, r->bytes, r->usage, r->bind, r->pooled ? "a slab's slot" : r->mem ? "made" : "made when first used");
  MP(ARG(3)) = (uptr)r; RET(S_OK);
}
// a texture's subresource rectangle into the GPU: rows of `pitch` bytes (block rows for compressed formats), slices
// `slice` bytes apart; in records of at most 4 MiB
static void write_texture(Res *r, u32 mip, u32 layer, u32 x, u32 y, u32 z, u32 w, u32 h, u32 d, u64 src, u32 pitch, u32 slice) {
  u32 block, bpe = fmt_bytes(r->format, &block);
  u32 bw = (w + block - 1) / block, bh = (h + block - 1) / block, row = bw * bpe;
  if (!pitch) pitch = row; if (!slice) slice = pitch * bh;
  for (u32 k = 0; k < d; k++) {
    u32 per = (4u << 20) / row; if (!per) per = 1;
    for (u32 b0 = 0; b0 < bh; b0 += per) {
      u32 n = bh - b0 < per ? bh - b0 : per;
      u8 *p = rec_begin(GPU_R_WRITE_TEXTURE, 36 + row * n);
      u32 *hw = (u32 *)p;
      hw[0] = r->o.id; hw[1] = mip; hw[2] = x; hw[3] = y + b0 * block; hw[4] = r->dim == 3 ? z + k : layer;
      hw[5] = bw * block; hw[6] = n * block; hw[7] = 1; hw[8] = row;
      for (u32 i = 0; i < n; i++) memcpy(p + 36 + (u64)i * row, (void *)GP(src + (u64)k * slice + (u64)(b0 + i) * pitch), row);
      rec_end();
    }
  }
}
static u32 mip_size(u32 v, u32 mip) { v >>= mip; return v ? v : 1; }
// (desc, initial data, &texture): Texture1D {w, mips, array, format, usage, bind, cpu, misc};
// Texture2D {w, h, mips, array, format, samples {count, quality}, usage, bind, cpu, misc}; Texture3D {w, h, d, mips, format, usage, bind, cpu, misc}
static void create_texture(Cpu *c, int dim) {
  u64 d = ARG(1), init = ARG(2), out = ARG(3);
  if (!d) { RET(E_INVALIDARG); return; }
  if (!out) { RET(S_FALSE); return; }
  Res *r = obj_new(K_TEX1D + dim - 1, sizeof(Res)); r->dim = (u32)dim; r->height = r->depth = r->samples = 1;
  if (dim == 1) { r->width = M32(d); r->mips = M32(d + 4); r->depth = M32(d + 8); r->format = M32(d + 12); r->usage = M32(d + 16); r->bind = M32(d + 20); r->cpu = M32(d + 24); r->misc = M32(d + 28); }
  else if (dim == 2) { r->width = M32(d); r->height = M32(d + 4); r->mips = M32(d + 8); r->depth = M32(d + 12); r->format = M32(d + 16); r->samples = M32(d + 20); r->usage = M32(d + 28); r->bind = M32(d + 32); r->cpu = M32(d + 36); r->misc = M32(d + 40); }
  else { r->width = M32(d); r->height = M32(d + 4); r->depth = M32(d + 8); r->mips = M32(d + 12); r->format = M32(d + 16); r->usage = M32(d + 20); r->bind = M32(d + 24); r->cpu = M32(d + 28); r->misc = M32(d + 32); }
  if (!r->samples) r->samples = 1; if (!r->depth) r->depth = 1;
  // WebGPU multisamples with 4 samples only: 2 become 4, 8 and more become 4 too (GetDesc still says what was asked)
  r->asked = r->samples; r->quality = dim == 2 ? M32(d + 24) : 0;
  if (r->samples > 1) {
    if (r->samples != 4) { static int told; if (!told++) rt_log("d3d11: a texture of %u samples is made with 4 (WebGPU's only multisample count)", r->samples); }
    r->samples = 4; r->mips = 1;
  }
  if (!r->mips) { u32 m = r->width > r->height ? r->width : r->height; if (dim == 3 && r->depth > m) m = r->depth; r->mips = 1; while (m > 1) { m >>= 1; r->mips++; } }
  u32 subs = r->mips * (dim == 3 ? 1 : r->depth);
  r->maps = calloc(subs, 8);
  res_record(r);
  mem_add(&mem.tex, tex_bytes(r)); mem_add(&mem.n_tex, 1);
  if (rt_trace) rt_log("d3d11: texture %u %ud %ux%ux%u format %u mips %u bind 0x%x usage %u", r->o.id, dim, r->width, r->height, r->depth, r->format, r->mips, r->bind, r->usage);
  if (init) for (u32 s = 0; s < subs; s++) { // D3D11_SUBRESOURCE_DATA {data, row pitch, slice pitch} for each subresource, mips first
    u64 sd = init + (u64)(PTR_SIZE + 8) * s; u32 mip = s % r->mips, layer = s / r->mips;
    if (MP(sd)) write_texture(r, mip, layer, 0, 0, 0, mip_size(r->width, mip), mip_size(r->height, mip), dim == 3 ? mip_size(r->depth, mip) : 1, MP(sd), M32(sd + PTR_SIZE), M32(sd + PTR_SIZE + 4));
  }
  MP(out) = (uptr)r; RET(S_OK);
}
IMP(d3d11, Device_CreateTexture1D) { create_texture(c, 1); }
IMP(d3d11, Device_CreateTexture2D) { create_texture(c, 2); }
IMP(d3d11, Device_CreateTexture3D) { create_texture(c, 3); }
IMP(d3d11, Device_CreateTexture2D1) { create_texture(c, 2); } // D3D11_TEXTURE2D_DESC1: the same, then a texture layout
IMP(d3d11, Device_CreateTexture3D1) { create_texture(c, 3); }
// the swap chain's back buffer (dxgi_swapchain.c): a render target and a shader resource
u64 rt_d3d11_backbuffer(u32 w, u32 h, u32 format) {
  Res *r = obj_new(K_TEX2D, sizeof(Res)); r->dim = 2; r->width = w; r->height = h; r->depth = r->mips = r->samples = 1; r->format = format;
  r->bind = 0x28; r->maps = calloc(1, 8);
  res_record(r); mem_add(&mem.tex, tex_bytes(r)); mem_add(&mem.n_tex, 1);
  return (uptr)r;
}
u32 rt_d3d11_id(u64 p) { D11 *o = obj(p); return o ? o->id : 0; }
void rt_d3d11_release(u64 p) { unref(obj(p)); }
u32 rt_d3d11_give(u64 p, u64 riid, u64 ppv) { D11 *o = obj(p); if (!o) return E_INVALIDARG; u32 hr = give(o, riid, ppv); if (hr == S_OK) ref(o); return hr; }
IMP(d3d11, Buffer_GetType) { if (ARG(1)) M32(ARG(1)) = 1; }
IMP(d3d11, Texture1D_GetType) { if (ARG(1)) M32(ARG(1)) = 2; }
IMP(d3d11, Texture2D_GetType) { if (ARG(1)) M32(ARG(1)) = 3; }
IMP(d3d11, Texture3D_GetType) { if (ARG(1)) M32(ARG(1)) = 4; }
IMP(d3d11, Child_SetEvictionPriority) {}
IMP(d3d11, Child_GetEvictionPriority) { RET(0); }
IMP(d3d11, Buffer_GetDesc) { Res *r = res_of(ARG(0)); u64 d = ARG(1); M32(d) = r->bytes; M32(d + 4) = r->usage; M32(d + 8) = r->bind; M32(d + 12) = r->cpu; M32(d + 16) = r->misc; M32(d + 20) = r->stride; }
IMP(d3d11, Texture1D_GetDesc) { Res *r = res_of(ARG(0)); u64 d = ARG(1); M32(d) = r->width; M32(d + 4) = r->mips; M32(d + 8) = r->depth; M32(d + 12) = r->format; M32(d + 16) = r->usage; M32(d + 20) = r->bind; M32(d + 24) = r->cpu; M32(d + 28) = r->misc; }
IMP(d3d11, Texture2D_GetDesc) {
  Res *r = res_of(ARG(0)); u64 d = ARG(1);
  M32(d) = r->width; M32(d + 4) = r->height; M32(d + 8) = r->mips; M32(d + 12) = r->depth; M32(d + 16) = r->format; M32(d + 20) = r->asked ? r->asked : r->samples; M32(d + 24) = r->quality;
  M32(d + 28) = r->usage; M32(d + 32) = r->bind; M32(d + 36) = r->cpu; M32(d + 40) = r->misc;
}
IMP(d3d11, Texture2D_GetDesc1) { imp_d3d11_Texture2D_GetDesc(c); M32(ARG(1) + 44) = 0; }
IMP(d3d11, Texture3D_GetDesc) { Res *r = res_of(ARG(0)); u64 d = ARG(1); M32(d) = r->width; M32(d + 4) = r->height; M32(d + 8) = r->depth; M32(d + 12) = r->mips; M32(d + 16) = r->format; M32(d + 20) = r->usage; M32(d + 24) = r->bind; M32(d + 28) = r->cpu; M32(d + 32) = r->misc; }
IMP(d3d11, Texture3D_GetDesc1) { imp_d3d11_Texture3D_GetDesc(c); M32(ARG(1) + 36) = 0; }

// ---- views: their descriptor words (rt/d3d12_cmd.h), made once ----
// the whole resource, as a view without a description sees it
static void buf_view(View *v, Res *r, u32 fmt, u32 first, u32 count, u32 flags);
static void view_whole(View *v, u32 kind, Res *r) {
  u32 dim = r->dim == 0 ? 1 : r->dim == 1 ? (r->depth > 1 ? 3 : 2) : r->dim == 3 ? 8 : r->samples > 1 ? (r->depth > 1 ? 7 : 6) : r->depth > 1 ? 5 : 4;
  if (kind == GPU_D_SRV && r->dim == 2 && (r->misc & 4)) dim = r->depth > 6 ? 10 : 9; // a cube
  if (kind == GPU_D_DSV) dim = r->dim == 1 ? (r->depth > 1 ? 2 : 1) : r->samples > 1 ? (r->depth > 1 ? 6 : 5) : r->depth > 1 ? 4 : 3;
  u32 w[8] = {kind, r->o.id, r->format, dim, 0, kind == GPU_D_SRV ? r->mips : 1, 0, r->depth};
  memcpy(v->w, w, 32); v->format = r->format; v->dim = dim;
  if (r->dim == 0) buf_view(v, r, r->format, 0, r->stride ? r->bytes / r->stride : r->bytes / 4, 0);
}
// a buffer's view: first element, count, element bytes (the structure's, 4 for raw, else the format's), flags
static void buf_view(View *v, Res *r, u32 fmt, u32 first, u32 count, u32 flags) {
  u32 block, e = (r->misc & 0x40) && r->stride ? r->stride : (flags & 1) || !fmt ? 4 : fmt_bytes(fmt, &block);
  v->first = first; v->count = count; v->w[4] = first; v->w[5] = count; v->w[6] = e; v->w[7] = flags;
}
static View *view_new(int k, Res *r) { if (r->dim == 0 && !r->pooled && !r->mem) res_ready(r); View *v = obj_new(k, sizeof(View)); v->res = r; ref(&r->o); return v; }
// (resource, desc, &view): D3D11_SHADER_RESOURCE_VIEW_DESC {format, dimension, union at 8}
IMP(d3d11, Device_CreateShaderResourceView) {
  Res *r = res_of(ARG(1)); u64 d = ARG(2);
  if (!r) { RET(E_INVALIDARG); return; }
  if (!ARG(3)) { RET(S_FALSE); return; }
  View *v = view_new(K_SRV, r); view_whole(v, GPU_D_SRV, r);
  if (d) {
    u32 fmt = M32(d), dim = M32(d + 4), *w = v->w; u64 u = d + 8;
    w[2] = fmt ? fmt : r->format; w[3] = dim; v->format = w[2]; v->dim = dim;
    switch (dim) {
    case 1: buf_view(v, r, w[2], M32(u), M32(u + 4), 0); break;              // buffer: first element, count
    case 11: w[3] = 1; buf_view(v, r, w[2], M32(u), M32(u + 4), M32(u + 8)); break;    // BufferEx: flags (1: raw); a buffer's view to the GPU
    case 2: case 4: case 8: case 9: w[4] = M32(u); w[5] = M32(u + 4); w[6] = 0; w[7] = dim == 9 ? 6 : 1; break;   // first mip, mips
    case 3: case 5: case 10: w[4] = M32(u); w[5] = M32(u + 4); w[6] = M32(u + 8); w[7] = M32(u + 12) * (dim == 10 ? 6 : 1); break; // arrays: first slice, count
    case 6: w[4] = 0; w[5] = 1; w[6] = 0; w[7] = 1; break;
    case 7: w[4] = 0; w[5] = 1; w[6] = M32(u); w[7] = M32(u + 4); break;
    }
    if (dim != 1 && dim != 11 && w[5] == 0xFFFFFFFFu) w[5] = r->mips - w[4];
  }
  MP(ARG(3)) = (uptr)v; RET(S_OK);
}
IMP(d3d11, Device_CreateShaderResourceView1) { imp_d3d11_Device_CreateShaderResourceView(c); } // the desc1's plane slices are 0
// D3D11_RENDER_TARGET_VIEW_DESC {format, dimension, union at 8}
IMP(d3d11, Device_CreateRenderTargetView) {
  Res *r = res_of(ARG(1)); u64 d = ARG(2);
  if (!r) { RET(E_INVALIDARG); return; }
  if (!ARG(3)) { RET(S_FALSE); return; }
  View *v = view_new(K_RTV, r); view_whole(v, GPU_D_RTV, r);   // (without a description: every slice of the first level)
  if (d) {
    v->w[7] = 1;
    u32 fmt = M32(d), dim = M32(d + 4), *w = v->w; u64 u = d + 8;
    w[2] = fmt ? fmt : r->format; w[3] = dim; v->format = w[2]; v->dim = dim;
    if (dim == 5 || dim == 3) { w[4] = M32(u); w[6] = M32(u + 4); w[7] = M32(u + 8); }       // arrays: mip, first slice, count
    else if (dim == 8) { w[4] = M32(u); w[6] = M32(u + 4); w[7] = M32(u + 8); }             // 3D: mip, first depth slice, count
    else if (dim == 7) { w[4] = 0; w[6] = M32(u); w[7] = M32(u + 4); }
    else if (dim == 6) { w[4] = 0; w[6] = 0; }
    else { w[4] = M32(u); w[6] = 0; }
  }
  MP(ARG(3)) = (uptr)v; RET(S_OK);
}
IMP(d3d11, Device_CreateRenderTargetView1) { imp_d3d11_Device_CreateRenderTargetView(c); }
// D3D11_DEPTH_STENCIL_VIEW_DESC {format, dimension, flags, union at 12}
IMP(d3d11, Device_CreateDepthStencilView) {
  Res *r = res_of(ARG(1)); u64 d = ARG(2);
  if (!r) { RET(E_INVALIDARG); return; }
  if (!ARG(3)) { RET(S_FALSE); return; }
  View *v = view_new(K_DSV, r); view_whole(v, GPU_D_DSV, r);
  if (d) {
    v->w[7] = 1;
    u32 fmt = M32(d), dim = M32(d + 4), *w = v->w; u64 u = d + 12;
    w[2] = fmt ? fmt : r->format; w[3] = dim; v->format = w[2]; v->dim = dim;
    if (dim == 2 || dim == 4) { w[4] = M32(u); w[6] = M32(u + 4); w[7] = M32(u + 8); }
    else if (dim == 6) { w[4] = 0; w[6] = M32(u); w[7] = M32(u + 4); }
    else if (dim == 5) w[4] = 0;
    else w[4] = M32(u);
  }
  MP(ARG(3)) = (uptr)v; RET(S_OK);
}
// D3D11_UNORDERED_ACCESS_VIEW_DESC {format, dimension, union at 8}
IMP(d3d11, Device_CreateUnorderedAccessView) {
  Res *r = res_of(ARG(1)); u64 d = ARG(2);
  if (!r) { RET(E_INVALIDARG); return; }
  if (!ARG(3)) { RET(S_FALSE); return; }
  View *v = view_new(K_UAV, r); view_whole(v, GPU_D_UAV, r); if (r->dim) v->w[5] = 1;
  if (d) {
    u32 fmt = M32(d), dim = M32(d + 4), *w = v->w; u64 u = d + 8;
    w[2] = fmt ? fmt : r->format; w[3] = dim; v->format = w[2]; v->dim = dim;
    if (dim == 1) buf_view(v, r, w[2], M32(u), M32(u + 4), M32(u + 8)); // buffer: first, count, flags (1: raw)
    else if (dim == 3 || dim == 5 || dim == 8) { w[4] = M32(u); w[6] = M32(u + 4); w[7] = M32(u + 8); }
    else { w[4] = M32(u); w[6] = 0; w[7] = 1; }
  }
  MP(ARG(3)) = (uptr)v; RET(S_OK);
}
IMP(d3d11, Device_CreateUnorderedAccessView1) { imp_d3d11_Device_CreateUnorderedAccessView(c); }
IMP(d3d11, SRV_GetResource) { View *v = (View *)obj(ARG(0)); ref(&v->res->o); MP(ARG(1)) = (uptr)v->res; }
IMP(d3d11, RTV_GetResource) { imp_d3d11_SRV_GetResource(c); }
IMP(d3d11, DSV_GetResource) { imp_d3d11_SRV_GetResource(c); }
IMP(d3d11, UAV_GetResource) { imp_d3d11_SRV_GetResource(c); }
// (view, &desc) What the view was made with, or, made without a description, what it is of: D3D11_*_VIEW_DESC, whose union
// has by dimension a buffer's first element, count and flags, or the level (a shader resource view's: and how many), and of
// an array or a volume the first slice and how many. bytes: the structure's (the desc1's end with a plane slice, 0)
static void view_desc(Cpu *c, u32 bytes) {
  View *v = (View *)obj(ARG(0)); const u32 *w = v->w, dim = v->dim, k = v->o.kind, ms = k == K_DSV ? 5 : 6; u64 d = ARG(1), u = d + (k == K_DSV ? 12 : 8);
  memset((void *)GP(d), 0, bytes); M32(d) = v->format; M32(d + 4) = dim;
  if (k != K_DSV && (dim == 1 || dim == 11)) { M32(u) = (u32)v->first; M32(u + 4) = (u32)v->count; if (k == K_UAV || dim == 11) M32(u + 8) = w[7]; return; }
  if (dim == ms) return;                                                                  // several samples: nothing to say
  if (dim == ms + 1) { M32(u) = w[6]; M32(u + 4) = w[7]; return; }                        // an array of such
  M32(u) = w[4];
  if (k == K_SRV) { M32(u + 4) = w[5]; if (dim == 3 || dim == 5 || dim == 10) { M32(u + 8) = w[6]; M32(u + 12) = dim == 10 ? w[7] / 6 : w[7]; } } // (10: an array of cubes)
  else if (k == K_DSV ? dim == 2 || dim == 4 : dim == 3 || dim == 5 || dim == 8) { M32(u + 4) = w[6]; M32(u + 8) = w[7]; }
}
IMP(d3d11, SRV_GetDesc) { view_desc(c, 24); }
IMP(d3d11, SRV_GetDesc1) { view_desc(c, 28); }
IMP(d3d11, RTV_GetDesc) { view_desc(c, 20); }
IMP(d3d11, RTV_GetDesc1) { view_desc(c, 24); }
IMP(d3d11, UAV_GetDesc) { view_desc(c, 20); }
IMP(d3d11, UAV_GetDesc1) { view_desc(c, 24); }
IMP(d3d11, DSV_GetDesc) { view_desc(c, 24); }

// ---- shaders and input layouts: the bytecode kept (the pipeline states carry it) ----
// the t and s registers a shader declares (dcl_resource, _raw, _structured; dcl_sampler in SHEX or SHDR): a stage's
// tables have rows up to its highest, the ones not set null. A table only as long as the views set ended before a
// register the shader reads, and the GPU read the words after it (the sampler table) as that register's view
static void shader_regs(Shader *s) {
  const u8 *b = s->code; u32 n = s->size;
  if (n < 32 || memcmp(b, "DXBC", 4)) return;
  u32 count; memcpy(&count, b + 28, 4);
  for (u32 i = 0; i < count && 32 + 4 * i + 4 <= n; i++) {
    u32 off, size; memcpy(&off, b + 32 + 4 * i, 4);
    if (off > n - 8 || (memcmp(b + off, "SHEX", 4) && memcmp(b + off, "SHDR", 4))) continue;
    memcpy(&size, b + off + 4, 4); if (size > n - 8 - off) return;
    const u32 *w = (const u32 *)(b + off + 8); u32 words = size / 4; if (words < 2) return;
    if (w[1] < words) words = w[1];
    for (u32 at = 2; at < words;) {
      u32 tok = w[at], op = tok & 0x7FF, len = tok >> 24 & 0x7F;
      if (op == 0x35 && at + 1 < words) len = w[at + 1];
      if (!len || len > words - at) break;
      if (op == 0x5D) s->prim = tok >> 11 & 0x3F;
      if ((op == 0x58 || op == 0xA1 || op == 0xA2 || op == 0x5A) && len >= 3) {
        u32 o = at + 1 + (tok >> 31), reg = o + 1 < at + len ? w[o + 1 + (w[o] >> 31)] : 0;
        if (op == 0x5A) { if (reg < 16 && reg + 1 > s->n_s) s->n_s = reg + 1; }
        else if (reg < 128 && reg + 1 > s->n_t) s->n_t = reg + 1;
      }
      at += len;
    }
  }
}
static void create_shader(Cpu *c, int k, u64 code, u64 size, u64 out) {
  if (!code || !size) { RET(E_INVALIDARG); return; }
  if (!out) { RET(S_FALSE); return; }
  Shader *s = obj_new(k, sizeof(Shader)); s->size = (u32)size; s->code = malloc(size); memcpy(s->code, (void *)GP(code), size); mem_add(&mem.shaders, size); mem_add(&mem.n_shaders, 1);
  shader_regs(s);
  // the back end is told of a vertex or pixel shader as soon as it is made, to compile it ahead of its first draw
  // (GPU_R_SHADER_MADE: the game's loading screen makes them, its level's first frames draw with them)
  if (k == K_VS || k == K_PS) {
    u32 *p = (u32 *)rec_begin(GPU_R_SHADER_MADE, 12 + (((u32)size + 3) & ~3u));
    p[0] = k == K_PS; p[1] = GPU_SHADER_STAGES_APART; p[2] = (u32)size; memcpy(p + 3, s->code, size);
    rec_end();
  }
  MP(out) = (uptr)s; RET(S_OK);
}
IMP(d3d11, Device_CreateVertexShader) { create_shader(c, K_VS, ARG(1), ARG(2), ARG(4)); }   // (code, size, class linkage, &shader)
IMP(d3d11, Device_CreatePixelShader) { create_shader(c, K_PS, ARG(1), ARG(2), ARG(4)); }
// WebGPU has no geometry, hull or domain stage. A hull or domain shader is refused (E_NOTIMPL, and *shader null), once
// said. A geometry shader is made, and a draw with one is drawn or not (no_strip): refused, ezEngine left its
// permutation half made (three bind group layouts and a pipeline layout never freed: its allocator's assert at exit).
static void no_stage(Cpu *c, const char *what, u64 out) {
  static int told; if (!told++) rt_log("d3d11: %s: E_NOTIMPL (WebGPU has no geometry, hull or domain stage)", what);
  if (out) MP(out) = 0;
  RET(0x80004001u);
}
IMP(d3d11, Device_CreateGeometryShader) { create_shader(c, K_GS, ARG(1), ARG(2), ARG(4)); }
IMP(d3d11, Device_CreateHullShader) { no_stage(c, "CreateHullShader", ARG(4)); }
IMP(d3d11, Device_CreateDomainShader) { no_stage(c, "CreateDomainShader", ARG(4)); }
IMP(d3d11, Device_CreateComputeShader) { create_shader(c, K_CS, ARG(1), ARG(2), ARG(4)); }
// (code, size, SO declaration, entries, strides, strides count, rasterized stream, linkage, &shader)
IMP(d3d11, Device_CreateGeometryShaderWithStreamOutput) { no_stage(c, "CreateGeometryShaderWithStreamOutput", ARG(9)); }
IMP(d3d11, Device_CreateClassLinkage) { if (!ARG(1)) { RET(E_INVALIDARG); return; } MP(ARG(1)) = (uptr)obj_new(K_LINKAGE, sizeof(D11)); RET(S_OK); }
// (elements, count, the vertex shader's code, size, &layout): D3D11_INPUT_ELEMENT_DESC {name, six words} is D3D12's
// (32 bytes for a 64-bit guest, 28 for a 32-bit one); kept as D3D12's 32 bytes, the names copied
#define IL_ELEM (PTR_SIZE + 24)
IMP(d3d11, Device_CreateInputLayout) {
  u64 e = ARG(1); u32 n = (u32)ARG(2);
  if (!ARG(5)) { RET(S_FALSE); return; }
  Layout *l = obj_new(K_IL, sizeof(Layout)); l->n = n;
  size_t names = 0; for (u32 i = 0; i < n; i++) names += strlen(GSTR(MP(e + IL_ELEM * i))) + 1;
  l->bytes = (u32)(32ull * n + names + 1); mem_add(&mem.layouts, l->bytes);
  l->elems = malloc(32ull * n + names + 1); char *at = (char *)l->elems + 32ull * n;
  for (u32 i = 0; i < n; i++) {
    u64 g = e + IL_ELEM * i;
    memcpy(l->elems + 32 * i + 8, (void *)GP(g + PTR_SIZE), 24);
    size_t len = strlen(GSTR(MP(g))) + 1; memcpy(at, GSTR(MP(g)), len); *(u64 *)(l->elems + 32 * i) = (uptr)at; at += len;
  }
  MP(ARG(5)) = (uptr)l; RET(S_OK);
}

// ---- state objects, kept in Direct3D 12's layout ----
// A state made again while one with the same description is alive is that one, with a reference more, as Direct3D 11
// has it. (Crimsonland makes its depth state again each frame: a pipeline state is kept for the objects it names, and
// two more came with every frame.)
static State *states[256];   // the states alive, by their kind and description (under d11_lock)
static u32 state_hash(const State *s) { u32 h = 2166136261u ^ s->o.kind; for (u32 i = 0; i < sizeof s->desc; i += 4) { u32 w; memcpy(&w, s->desc + i, 4); h = (h ^ w) * 16777619u; } return (h ^ h >> 16) & 255; }
static State *state_made(State *s) {   // s, just made and nobody's yet, or the one alive like it
  State **list = &states[state_hash(s)], *t;
  pthread_mutex_lock(&d11_lock);
  for (t = *list; t; t = t->next) {
    if (t->o.kind != s->o.kind || memcmp(t->desc, s->desc, sizeof s->desc)) continue;
    s32 n = __atomic_load_n(&t->o.refs, __ATOMIC_RELAXED);   // (0: another thread let go of it last, and it ends)
    while (n > 0 && !__atomic_compare_exchange_n(&t->o.refs, &n, n + 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {}
    if (n > 0) break;
  }
  if (!t) { s->next = *list; *list = s; }
  pthread_mutex_unlock(&d11_lock);
  if (t) free(s);
  return t ? t : s;
}
static void state_gone(State *s) {
  pthread_mutex_lock(&d11_lock);
  for (State **p = &states[state_hash(s)]; *p; p = &(*p)->next) if (*p == s) { *p = s->next; break; }
  pthread_mutex_unlock(&d11_lock);
}
// D3D12_BLEND_DESC (328 bytes): a2c, independent, 8 x {enable, logic enable, src, dst, op, src a, dst a, op a, logic op, mask}
static void blend_default(u8 *b) { memset(b, 0, 328); for (int i = 0; i < 8; i++) { u32 *t = (u32 *)(b + 8 + 40 * i); t[2] = 2; t[3] = 1; t[4] = 1; t[5] = 2; t[6] = 1; t[7] = 1; t[8] = 4; t[9] = 0xF; } }
static void create_blend(Cpu *c, int one) { // (desc, &state): D3D11_BLEND_DESC's targets are 32 bytes, D3D11_BLEND_DESC1's 40 (D3D12's)
  u64 d = ARG(1); if (!d) { RET(E_INVALIDARG); return; }
  if (!ARG(2)) { RET(S_FALSE); return; }
  State *s = obj_new(K_BLEND, sizeof(State)); u8 *b = s->desc; blend_default(b);
  memcpy(b, (void *)GP(d), 8);
  for (int i = 0; i < 8; i++) {
    u32 *t = (u32 *)(b + 8 + 40 * i);
    if (one) memcpy(t, (void *)GP(d + 8 + 40 * i), 40);
    else { u64 q = d + 8 + 32 * i; t[0] = M32(q); t[1] = 0; for (int k = 0; k < 6; k++) t[2 + k] = M32(q + 4 + 4 * k); t[8] = 4; t[9] = M8(q + 28); }
  }
  MP(ARG(2)) = (uptr)state_made(s); RET(S_OK);
}
IMP(d3d11, Device_CreateBlendState) { create_blend(c, 0); }
IMP(d3d11, Device_CreateBlendState1) { create_blend(c, 1); }
// ours: D3D12_RASTERIZER_DESC (44 bytes) and then ScissorEnable at 44
static void rast_default(u8 *b) { u32 *r = (u32 *)b; memset(b, 0, 48); r[0] = 3; r[1] = 3; r[6] = 1; }
static void create_rast(Cpu *c, int version) { // D3D11_RASTERIZER_DESC {fill, cull, ccw, bias, clamp, slope, clip, scissor, msaa, aa lines}, then forced samples, conservative
  u64 d = ARG(1); if (!d) { RET(E_INVALIDARG); return; }
  if (!ARG(2)) { RET(S_FALSE); return; }
  State *s = obj_new(K_RAST, sizeof(State)); u32 *r = (u32 *)s->desc; rast_default(s->desc);
  for (int i = 0; i < 7; i++) r[i] = M32(d + 4 * i);
  r[7] = M32(d + 32); r[8] = M32(d + 36); r[9] = version >= 1 ? M32(d + 40) : 0; r[10] = version >= 2 ? M32(d + 44) : 0; r[11] = M32(d + 28);
  MP(ARG(2)) = (uptr)state_made(s); RET(S_OK);
}
IMP(d3d11, Device_CreateRasterizerState) { create_rast(c, 0); }
IMP(d3d11, Device_CreateRasterizerState1) { create_rast(c, 1); }
IMP(d3d11, Device_CreateRasterizerState2) { create_rast(c, 2); }
// D3D11_DEPTH_STENCIL_DESC is D3D12's (52 bytes)
static void depth_default(u8 *b) { u32 *d = (u32 *)b; memset(b, 0, 52); d[0] = 1; d[1] = 1; d[2] = 2; b[16] = 0xFF; b[17] = 0xFF; for (int f = 0; f < 2; f++) { d[5 + 4 * f] = 1; d[6 + 4 * f] = 1; d[7 + 4 * f] = 1; d[8 + 4 * f] = 8; } }
IMP(d3d11, Device_CreateDepthStencilState) {
  u64 d = ARG(1); if (!d) { RET(E_INVALIDARG); return; }
  if (!ARG(2)) { RET(S_FALSE); return; }
  State *s = obj_new(K_DEPTH, sizeof(State)); memcpy(s->desc, (void *)GP(d), 52);
  MP(ARG(2)) = (uptr)state_made(s); RET(S_OK);
}
// D3D11_SAMPLER_DESC is D3D12's: its descriptor's words
IMP(d3d11, Device_CreateSamplerState) {
  u64 d = ARG(1); if (!d) { RET(E_INVALIDARG); return; }
  if (!ARG(2)) { RET(S_FALSE); return; }
  State *s = obj_new(K_SAMPLER, sizeof(State)); u32 *w = (u32 *)s->desc;
  w[0] = GPU_D_SAMPLER; w[1] = M32(d); w[2] = M32(d + 4); w[3] = M32(d + 8); w[4] = M32(d + 12); w[5] = M32(d + 20); w[6] = M32(d + 24); w[7] = M32(d + 48);
  memcpy(s->desc + 32, (void *)GP(d), 52);
  MP(ARG(2)) = (uptr)state_made(s); RET(S_OK);
}
IMP(d3d11, BlendState_GetDesc) { State *s = (State *)obj(ARG(0)); u64 d = ARG(1); memcpy((void *)GP(d), s->desc, 8); for (int i = 0; i < 8; i++) { u32 *t = (u32 *)(s->desc + 8 + 40 * i); u64 q = d + 8 + 32 * i; M32(q) = t[0]; for (int k = 0; k < 6; k++) M32(q + 4 + 4 * k) = t[2 + k]; M32(q + 28) = t[9] & 0xFF; } }
IMP(d3d11, BlendState_GetDesc1) { State *s = (State *)obj(ARG(0)); memcpy((void *)GP(ARG(1)), s->desc, 328); }
IMP(d3d11, RasterizerState_GetDesc) { State *s = (State *)obj(ARG(0)); u32 *r = (u32 *)s->desc; u64 d = ARG(1); for (int i = 0; i < 7; i++) M32(d + 4 * i) = r[i]; M32(d + 28) = r[11]; M32(d + 32) = r[7]; M32(d + 36) = r[8]; }
IMP(d3d11, RasterizerState_GetDesc1) { imp_d3d11_RasterizerState_GetDesc(c); M32(ARG(1) + 40) = ((u32 *)((State *)obj(ARG(0)))->desc)[9]; }
IMP(d3d11, RasterizerState_GetDesc2) { imp_d3d11_RasterizerState_GetDesc1(c); M32(ARG(1) + 44) = ((u32 *)((State *)obj(ARG(0)))->desc)[10]; }
IMP(d3d11, DepthStencilState_GetDesc) { State *s = (State *)obj(ARG(0)); memcpy((void *)GP(ARG(1)), s->desc, 52); }
IMP(d3d11, SamplerState_GetDesc) { State *s = (State *)obj(ARG(0)); memcpy((void *)GP(ARG(1)), s->desc + 32, 52); }

// ---- queries: answered once the batch of their End has run, without waiting for it (GetData says S_FALSE until then)
// D3D11_QUERY_DESC {type, misc}: event 0, occlusion 1, timestamp 2, timestamp disjoint 3, statistics 4, predicate 5
// An occlusion query or predicate counts its samples on the GPU (Direct3D 12's query records): the back end writes the
// count into a buffer of its own, in guest memory, when the batch runs.
// A timestamp is the GPU's time the same way (GPU_L_TIMESTAMP), where the back end has it: an engine measures the card
// with it (Unreal Engine's benchmark chooses the game's settings so). Else, and on a virtual clock, whose runs send
// the same records each time, it is the CPU's time at End (timestamps_of_gpu 0).
// The answers are 8 bytes each, side by side in buffers of ANSWERS of them, which stay. (Each query had a buffer of its own:
// Unreal Engine makes its queries anew each frame, and Gothic 1 Remake 106 of them. The back end made and ended a GPU
// buffer for each, and what it keeps of the bindings it has worked out is all old once enough buffers have ended.)
// The place of a query that has ended is the next one's at once: the ring writes answers in the order they were asked
// for, so what is still to come for the old query is there before the new one's, and the app is told the new one's then.
// The back end counts a query's samples under its place too: (the buffer's id, the place)
#define ANSWERS 8192u                                     // 64 KiB
static struct { Res *buf[512]; u32 n, *free, n_free; } answers;   // (n: places given out so far; under pool.lock)
static Res *answers_of(u32 a) { return answers.buf[(a - 1) / ANSWERS]; }
static u32 answer_new(void) {   // (0: no memory)
  pthread_mutex_lock(&pool.lock);
  u32 a = 0, k = answers.n / ANSWERS;
  if (answers.n_free) a = answers.free[--answers.n_free];
  else if (k < sizeof answers.buf / sizeof *answers.buf) {
    if (!answers.buf[k]) {
      u32 *f = realloc(answers.free, 4ull * (k + 1) * ANSWERS); if (f) answers.free = f;
      void *m = f ? aligned_alloc(256, 8 * ANSWERS) : 0;
      if (m) {
        Res *r = obj_new(K_BUFFER, sizeof(Res)); r->bytes = r->width = r->slot_bytes = 8 * ANSWERS; r->height = r->depth = r->mips = r->samples = r->slots = 1;
        r->mem = (uptr)m; memset(m, 0, 8 * ANSWERS); r->busy = calloc(1, 4); own_bytes += r->slot_bytes; if (own_bytes > own_most) own_most = own_bytes; own_count(r, 1);
        res_record(r); answers.buf[k] = r;
      }
    }
    if (answers.buf[k]) a = ++answers.n;
  }
  pthread_mutex_unlock(&pool.lock);
  return a;
}
static void answer_gone(u32 a) { pthread_mutex_lock(&pool.lock); answers.free[answers.n_free++] = a; pthread_mutex_unlock(&pool.lock); }
static u32 answer_at_id(u32 a) { return answers_of(a)->o.id; }
static u32 answer_place(u32 a) { return (a - 1) % ANSWERS; }
static u64 answer_of(u32 a) { return ((u64 *)(uptr)answers_of(a)->mem)[answer_place(a)]; }
static int timestamps_of_gpu(void) {
  static int has = -1; if (has >= 0) return has;
  if (rt_clock_virtual()) return has = 0;
  // (what the device can do is said once any record was read: rt/d3d12_cmd.h)
  if (!ring || !__atomic_load_n(&ring[GPU_H_HEAD], __ATOMIC_ACQUIRE)) { u32 a = answer_new(); if (a) answer_gone(a); }
  rt_gpu_drain();
  return has = (__atomic_load_n(&ring[GPU_H_FEATURES], __ATOMIC_ACQUIRE) & GPU_FEATURE_TIMESTAMP) != 0;
}
IMP(d3d11, Device_CreateQuery) {
  u64 d = ARG(1); if (!d) { RET(E_INVALIDARG); return; }
  if (!ARG(2)) { RET(S_FALSE); return; }
  Query *q = obj_new(K_QUERY, sizeof(Query)); q->type = M32(d); q->misc = M32(d + 4);
  if ((q->type == 1 || q->type == 5 || (q->type == 2 && timestamps_of_gpu())) && !(q->answer = answer_new())) { free(q); RET(E_OUTOFMEMORY); return; }
  MP(ARG(2)) = (uptr)q; RET(S_OK);
}
IMP(d3d11, Device_CreateQuery1) { imp_d3d11_Device_CreateQuery(c); }
IMP(d3d11, Device_CreatePredicate) { imp_d3d11_Device_CreateQuery(c); }
IMP(d3d11, Query_GetDataSize) { Query *q = (Query *)obj(ARG(0)); static const u32 size[] = {4, 8, 8, 16, 88, 4, 16, 16}; RET(q->type < 8 ? size[q->type] : 8); }
IMP(d3d11, Query_GetDesc) { Query *q = (Query *)obj(ARG(0)); M32(ARG(1)) = q->type; M32(ARG(1) + 4) = q->misc; }
IMP(d3d11, Query_GetDesc1) { imp_d3d11_Query_GetDesc(c); M32(ARG(1) + 8) = 0; }

// ---- the immediate context ----
static Ctx *make_context(void) {
  Ctx *x = obj_new(K_CONTEXT, sizeof(Ctx));
  x->batch = 1; x->fresh = 1; x->topology = 0; x->sample_mask = 0xFFFFFFFFu;
  for (int i = 0; i < 4; i++) x->blend_factor[i] = 1;
  x->arena = x->arenas[0] = (uptr)aligned_alloc(256, ARENA_BYTES); x->n_arenas = 1;
  return x;
}
#define CTX Ctx *x = (Ctx *)obj(ARG(0)); if (!x) return
IMP(d3d11, Context_QueryInterface) {
  u64 riid = ARG(1), ppv = ARG(2); if (!ppv) { RET(E_POINTER); return; }
  if (has_iid(K_CONTEXT, riid)) { ref(&the_ctx->o); MP(ppv) = ARG(0); RET(S_OK); return; }
  if (iid_is(riid, "b2daad8b-03d4-4dbf-95eb-32ab4b63d0ab")) { // ID3DUserDefinedAnnotation: markers, which we drop
    static u64 annotation; if (!annotation) { gptr *o = calloc(1, 16); o[0] = (gptr)vtable(K_ANNOTATION); annotation = (uptr)o; }
    MP(ppv) = annotation; RET(S_OK); return;
  }
  MP(ppv) = 0; RET(E_NOINTERFACE);
}
IMP(d3d11, Annotation_QueryInterface) { if (ARG(2)) MP(ARG(2)) = 0; RET(E_NOINTERFACE); }
IMP(d3d11, Annotation_AddRef) { RET(2); }
IMP(d3d11, Annotation_Release) { RET(1); }
IMP(d3d11, Annotation_BeginEvent) { RET(-1); } // (name): not nested anywhere
IMP(d3d11, Annotation_EndEvent) { RET(-1); }
IMP(d3d11, Annotation_SetMarker) {}
IMP(d3d11, Annotation_GetStatus) { RET(0); }
IMP(d3d11, Context_AddRef) { RET(++the_ctx->o.refs); }
IMP(d3d11, Context_Release) { RET(the_ctx->o.refs > 1 ? --the_ctx->o.refs : 1); }
IMP(d3d11, Context_GetType) { RET(0); }          // immediate
IMP(d3d11, Context_GetContextFlags) { RET(0); }
IMP(d3d11, Context_Flush) { CTX; ctx_flush(x); }
IMP(d3d11, Context_Flush1) { CTX; ctx_flush(x); }
IMP(d3d11, Context_SetMarkerInt) {}
IMP(d3d11, Context_BeginEventInt) {}
IMP(d3d11, Context_EndEvent) {}
IMP(d3d11, Context_IsAnnotationEnabled) { RET(0); }
// the immediate context records no command list (DXGI_ERROR_INVALID_CALL); ExecuteCommandList is with the deferred
// contexts, at the end
IMP(d3d11, Context_FinishCommandList) { if (ARG(2)) MP(ARG(2)) = 0; RET(0x887A0001u); }
IMP(d3d11, Context_GetHardwareProtectionState) { if (ARG(1)) M32(ARG(1)) = 0; }
IMP(d3d11, Context_SetHardwareProtectionState) {}

// bindings: (start, count, objects) into a stage's array
static void set_many(void *arr, u32 cap, u32 start, u32 n, u64 list, u32 *count, int *dirty) {
  D11 **a = arr;
  for (u32 i = 0; i < n && start + i < cap; i++) { D11 *o = list ? obj(MP(list + PTR_SIZE * i)) : 0; if (a[start + i] != o) { hold(&a[start + i], o); if (dirty) *dirty = 1; } }
  if (count) { u32 top = 0; for (u32 i = 0; i < cap; i++) if (a[i]) top = i + 1; *count = top; }
}
static Stage *stage_of(Ctx *x, int s) { return s < STAGES ? &x->st[s] : &x->cs; }
static void set_cbs(Cpu *c, int s, u64 firsts, u64 counts) { // (start, count, buffers[, first constants, counts])
  CTX; Stage *st = stage_of(x, s); u32 start = (u32)ARG(1), n = (u32)ARG(2);
  set_many(st->cb, 14, start, n, ARG(3), 0, &st->dirty);
  for (u32 i = 0; i < n && start + i < 14; i++) { st->cb_first[start + i] = firsts ? M32(firsts + 4 * i) : 0; st->cb_count[start + i] = counts ? M32(counts + 4 * i) : 0; }
  st->dirty = 1;
}
static void set_srvs(Cpu *c, int s) { CTX; Stage *st = stage_of(x, s); set_many(st->srv, 128, (u32)ARG(1), (u32)ARG(2), ARG(3), &st->n_srv, &st->dirty); }
static void set_smps(Cpu *c, int s) { CTX; Stage *st = stage_of(x, s); set_many(st->smp, 16, (u32)ARG(1), (u32)ARG(2), ARG(3), &st->n_smp, &st->smp_dirty); }
static void set_shader(Cpu *c, int s) { CTX; Stage *st = stage_of(x, s); hold(&st->shader, obj(ARG(1))); }
IMP(d3d11, Context_VSSetConstantBuffers) { set_cbs(c, 0, 0, 0); }
IMP(d3d11, Context_PSSetConstantBuffers) { set_cbs(c, 1, 0, 0); }
IMP(d3d11, Context_CSSetConstantBuffers) { set_cbs(c, ST_CS, 0, 0); }
IMP(d3d11, Context_VSSetConstantBuffers1) { set_cbs(c, 0, ARG(4), ARG(5)); }
IMP(d3d11, Context_PSSetConstantBuffers1) { set_cbs(c, 1, ARG(4), ARG(5)); }
IMP(d3d11, Context_CSSetConstantBuffers1) { set_cbs(c, ST_CS, ARG(4), ARG(5)); }
IMP(d3d11, Context_VSSetShaderResources) { set_srvs(c, 0); }
IMP(d3d11, Context_PSSetShaderResources) { set_srvs(c, 1); }
IMP(d3d11, Context_CSSetShaderResources) { set_srvs(c, ST_CS); }
IMP(d3d11, Context_VSSetSamplers) { set_smps(c, 0); }
IMP(d3d11, Context_PSSetSamplers) { set_smps(c, 1); }
IMP(d3d11, Context_CSSetSamplers) { set_smps(c, ST_CS); }
IMP(d3d11, Context_VSSetShader) { set_shader(c, 0); } // (shader, class instances, count)
IMP(d3d11, Context_PSSetShader) { set_shader(c, 1); }
IMP(d3d11, Context_CSSetShader) { set_shader(c, ST_CS); }
// the stages without a table yet (hull, domain): a shader set there is noted once, and its draws go without it
static void unsupported_stage(Cpu *c, const char *what) { static int told; if (ARG(1) && !told) { told = 1; rt_log("d3d11: %s: the hull and domain stages are not drawn yet", what); } }
IMP(d3d11, Context_GSSetShader) { set_shader(c, ST_GS); }   // (its draws: prepare_draw)
IMP(d3d11, Context_HSSetShader) { unsupported_stage(c, "HSSetShader"); }
IMP(d3d11, Context_DSSetShader) { unsupported_stage(c, "DSSetShader"); }
IMP(d3d11, Context_GSSetConstantBuffers) { set_cbs(c, ST_GS, 0, 0); }
IMP(d3d11, Context_HSSetConstantBuffers) {}
IMP(d3d11, Context_DSSetConstantBuffers) {}
IMP(d3d11, Context_GSSetConstantBuffers1) { set_cbs(c, ST_GS, ARG(4), ARG(5)); }
IMP(d3d11, Context_HSSetConstantBuffers1) {}
IMP(d3d11, Context_DSSetConstantBuffers1) {}
IMP(d3d11, Context_GSSetShaderResources) { set_srvs(c, ST_GS); }
IMP(d3d11, Context_HSSetShaderResources) {}
IMP(d3d11, Context_DSSetShaderResources) {}
IMP(d3d11, Context_GSSetSamplers) { set_smps(c, ST_GS); }
IMP(d3d11, Context_HSSetSamplers) {}
IMP(d3d11, Context_DSSetSamplers) {}
IMP(d3d11, Context_CSSetUnorderedAccessViews) { // (start, count, views, initial counts)
  CTX; set_many(x->cs_uav, 64, (u32)ARG(1), (u32)ARG(2), ARG(3), &x->n_cs_uav, &x->cs.dirty);
}
IMP(d3d11, Context_IASetInputLayout) { CTX; hold(&x->il, obj(ARG(1))); }
IMP(d3d11, Context_IASetPrimitiveTopology) { CTX; x->topology = (u32)ARG(1); }
IMP(d3d11, Context_IASetVertexBuffers) { // (start, count, buffers, strides, offsets)
  CTX; u32 start = (u32)ARG(1), n = (u32)ARG(2);
  for (u32 i = 0; i < n && start + i < 32; i++) {
    u32 k = start + i; hold(&x->vb[k].buf, ARG(3) ? obj(MP(ARG(3) + PTR_SIZE * i)) : 0);
    x->vb[k].stride = ARG(4) ? M32(ARG(4) + 4 * i) : 0; x->vb[k].offset = ARG(5) ? M32(ARG(5) + 4 * i) : 0;
  }
  x->n_vb = 0; for (u32 i = 0; i < 32; i++) if (x->vb[i].buf) x->n_vb = i + 1;
  x->vb_dirty = 1;
}
IMP(d3d11, Context_IASetIndexBuffer) { CTX; hold(&x->ib, obj(ARG(1))); x->ib_format = (u32)ARG(2); x->ib_offset = (u32)ARG(3); x->ib_dirty = 1; }
IMP(d3d11, Context_OMSetBlendState) { // (state, factor[4], sample mask)
  CTX; hold(&x->blend, obj(ARG(1)));
  if (ARG(2)) memcpy(x->blend_factor, (void *)GP(ARG(2)), 16); else for (int i = 0; i < 4; i++) x->blend_factor[i] = 1;
  x->sample_mask = (u32)ARG(3); x->om_dirty = 1;
}
IMP(d3d11, Context_OMSetDepthStencilState) { CTX; hold(&x->depth, obj(ARG(1))); x->stencil_ref = (u32)ARG(2); x->om_dirty = 1; }
IMP(d3d11, Context_RSSetState) { CTX; hold(&x->rast, obj(ARG(1))); x->vp_dirty = 1; }
IMP(d3d11, Context_RSSetViewports) { CTX; u32 n = (u32)ARG(1); if (n > 16) n = 16; x->n_vp = n; if (n) memcpy(x->vp, (void *)GP(ARG(2)), 24ull * n); x->vp_dirty = 1; }
IMP(d3d11, Context_RSSetScissorRects) { CTX; u32 n = (u32)ARG(1); if (n > 16) n = 16; x->n_sc = n; if (n) memcpy(x->sc, (void *)GP(ARG(2)), 16ull * n); x->vp_dirty = 1; }
static void set_targets(Ctx *x, u32 n, u64 rtvs, u64 dsv) {
  for (u32 i = 0; i < 8; i++) hold(&x->rtv[i], i < n && rtvs ? obj(MP(rtvs + PTR_SIZE * i)) : 0);
  hold(&x->dsv, obj(dsv)); x->n_rtv = n > 8 ? 8 : n; x->rt_dirty = 1;
}
// (count, views, depth view): the views the pixel shader writes go too, as with the call below and none of them
IMP(d3d11, Context_OMSetRenderTargets) {
  CTX; set_targets(x, (u32)ARG(1), ARG(2), ARG(3));
  for (u32 i = 0; i < 8; i++) if (x->st[1].uav[i]) { hold(&x->st[1].uav[i], 0); x->st[1].dirty = 1; }
}
// (count, views, depth view, first UAV slot, UAV count, UAVs, initial counts): D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL is ~0
IMP(d3d11, Context_OMSetRenderTargetsAndUnorderedAccessViews) {
  CTX; if ((u32)ARG(1) != 0xFFFFFFFFu) set_targets(x, (u32)ARG(1), ARG(2), ARG(3));
  u32 first = (u32)ARG(4), n = (u32)ARG(5);
  if (n != 0xFFFFFFFFu) { for (u32 i = 0; i < 8; i++) hold(&x->st[1].uav[i], i >= first && i < first + n && ARG(6) ? obj(MP(ARG(6) + PTR_SIZE * (i - first))) : 0); x->st[1].dirty = 1; }
}
IMP(d3d11, Context_SetPredication) {}
IMP(d3d11, Context_SOSetTargets) { if ((u32)ARG(1)) { static int told; if (!told) { told = 1; rt_log("d3d11: SOSetTargets: stream output is not drawn"); } } }
IMP(d3d11, Context_SetResourceMinLOD) {}
IMP(d3d11, Context_GetResourceMinLOD) { FRET(0); }

// ---- draws ----
// the one root signature of draws (and the one of dispatches): RTS0, version 1.0
static u32 root_ids[2];
static u32 root_signature(int compute) {
  if (root_ids[compute]) return root_ids[compute];
  u32 b[128] = {0}, n = 0, np = compute ? 2 : 2 * STAGES;
  b[n++] = 1; b[n++] = np; b[n++] = 24; b[n++] = 0; b[n++] = 0; b[n++] = 1; // version, params, at, static samplers, at, flags
  u32 params = n; n += 3 * np;
  for (u32 p = 0; p < np; p++) {
    u32 vis = compute ? 0 : p < 2 ? 1 : p < 4 ? 5 : 4, sampler = p & 1;
    b[params + 3 * p] = 0; b[params + 3 * p + 1] = vis; b[params + 3 * p + 2] = 4 * n;
    u32 *t = b + n; n += 2;
    t[1] = 4 * n;
    if (sampler) { t[0] = 1; u32 r[5] = {3, 16, 0, 0, 0}; memcpy(b + n, r, 20); n += 5; }
    else {   // b0-b13 at 0, u0-u7 (u0-u63 for compute) at 14, t0-t127 after them
      u32 uavs = compute ? 64 : 8;
      t[0] = 3; u32 r[15] = {2, 14, 0, 0, 0, 1, uavs, 0, 0, 14, 0, 128, 0, 0, 14 + uavs}; memcpy(b + n, r, 60); n += 15;
    }
  }
  u32 id = new_id(); u8 *p = rec_begin(GPU_R_ROOTSIG, 8 + 4 * n);
  ((u32 *)p)[0] = id; ((u32 *)p)[1] = 4 * n; memcpy(p + 8, b, 4 * n); rec_end();
  return root_ids[compute] = id;
}
// the tables of a draw or dispatch: room for the most it writes, made before its words begin. A full arena is left
// for another the GPU is done with (the last batch that read it has run), or a new one, up to 8 of 4 MiB; only then
// does the context wait for the GPU (before, at each full arena: a draw that moves a constant buffer writes a table,
// 3,072 a frame filled one in three frames). The tables are written again in the next.
#define ARENA_DRAW (STAGES * 32 * (14 + 64 + 128 + 16) + 256)
static void arena_room(Ctx *x) {
  if (x->arena_used + ARENA_DRAW <= ARENA_BYTES) return;
  ctx_flush(x); x->arena_last[x->arena_at] = x->batch - 1;
  u32 pick = ~0u;
  for (u32 i = 1; i < x->n_arenas && pick == ~0u; i++) { u32 k = (x->arena_at + i) % x->n_arenas; if (!batch_busy(x, x->arena_last[k])) pick = k; }
  if (pick == ~0u && x->n_arenas < 8) { u64 a = (uptr)aligned_alloc(256, ARENA_BYTES); if (a) { pick = x->n_arenas++; x->arenas[pick] = a; x->arena_last[pick] = 0; } }
  if (pick == ~0u) { ctx_finish(x); pick = (x->arena_at + 1) % x->n_arenas; }
  x->arena_at = pick; x->arena = x->arenas[pick]; x->arena_used = 0;
  for (int s = 0; s < STAGES; s++) { x->st[s].dirty = x->st[s].smp_dirty = 1; } x->cs.dirty = x->cs.smp_dirty = 1;
}
static u32 *arena(Ctx *x, u32 bytes) {
  bytes = (bytes + 63) & ~63u;
  u32 *p = (u32 *)(uptr)(x->arena + x->arena_used); x->arena_used += bytes;
  return p;
}
static void cbv_words(u32 *w, Stage *st, u32 i) {
  memset(w, 0, 32);
  Res *b = st->cb[i]; if (!b) return;
  u64 va = slot_va(b) + 16ull * st->cb_first[i]; u32 size = st->cb_count[i] ? 16 * st->cb_count[i] : b->bytes;
  w[0] = GPU_D_CBV; w[2] = (u32)va; w[3] = (u32)(va >> 32); w[4] = size;
}
// a view's words in a table; a buffer's with the number it has now (more_slots gives it another than the view was made
// with; one of the slabs is a part of theirs) and the first element moved to the slot it is at now (Map's DISCARD renames). A slot need not begin at a whole
// element: 12 bytes (R32G32B32) do not divide a multiple of 256. The bytes left go beside it (GPU_VIEW_REST_SHIFT)
static void view_words(u32 *t, View *v) {
  if (!v) { memset(t, 0, 32); return; }
  memcpy(t, v->w, 32);
  Res *r = v->res; if (r->dim) return;
  u64 at = slot_off(r);   // (first: a buffer of the slabs has its number and its place from its first slot on)
  t[1] = gpu_id(r); t[7] &= (1u << GPU_VIEW_REST_SHIFT) - 1;
  if (at) { if (!t[6]) t[6] = 4; t[4] += (u32)(at / t[6]); t[7] |= (u32)(at % t[6]) << GPU_VIEW_REST_SHIFT; }
}
// which slots the buffers a stage's views show are at: their table is written again when one moves
static u32 slots_sig(Stage *st, View **uav, u32 uavs) {
  u32 h = 2166136261u;
  // (its number too: one that gets more slots is a new resource at a new place)
  for (u32 i = 0; i < st->n_srv; i++) {
    Res *r = st->srv[i] ? st->srv[i]->res : 0;
    if (r && r->pooled) { u64 va = slot_va(r); h = ((h ^ i) * 16777619u ^ (u32)va) * 16777619u ^ (u32)(va >> 32); }
    else if (r && r->slots > 1) h = ((h ^ (i << 16 | r->cur)) * 16777619u ^ r->o.id) * 16777619u;
  }
  for (u32 i = 0; i < uavs; i++) if (uav[i] && uav[i]->res->slots > 1) h = ((h ^ ((128 + i) << 16 | uav[i]->res->cur)) * 16777619u ^ uav[i]->res->o.id) * 16777619u;
  return h;
}
// a stage's table: b0-b13, the unordered access views, the shader resources up to the last bound
// (rows: the views set, or the shader's registers when it declares more)
static u32 t_rows(Stage *st) { u32 n = st->shader ? st->shader->n_t : 0; return st->n_srv > n ? st->n_srv : n; }
static u32 s_rows(Stage *st) { u32 n = st->shader ? st->shader->n_s : 0; return st->n_smp > n ? st->n_smp : n ? n : 1; }
static u64 stage_table(Ctx *x, Stage *st, View **uav, u32 uavs) {
  u32 rows = t_rows(st), n = 14 + uavs + rows; u32 *t = arena(x, 32 * n);
  for (u32 i = 0; i < 14; i++) { cbv_words(t + 8 * i, st, i); st->cb_va[i] = st->cb[i] ? slot_va(st->cb[i]) : 0; }
  for (u32 i = 0; i < uavs; i++) view_words(t + 8 * (14 + i), uav[i]);
  for (u32 i = 0; i < rows; i++) view_words(t + 8 * (14 + uavs + i), i < st->n_srv ? st->srv[i] : 0);
  st->dirty = 0; st->slots_sig = slots_sig(st, uav, uavs); st->t_rows = rows;
  return (uptr)t;
}
static u64 sampler_table(Ctx *x, Stage *st) {
  u32 n = s_rows(st); u32 *t = arena(x, 32 * n);
  for (u32 i = 0; i < n; i++) { if (i < st->n_smp && st->smp[i]) memcpy(t + 8 * i, st->smp[i]->desc, 32); else memset(t + 8 * i, 0, 32); }
  st->smp_dirty = 0; st->s_rows = n;
  return (uptr)t;
}
static int cbs_moved(Stage *st, View **uav, u32 uavs) { for (u32 i = 0; i < 14; i++) if ((st->cb[i] ? slot_va(st->cb[i]) : 0) != st->cb_va[i]) return 1; return slots_sig(st, uav, uavs) != st->slots_sig; }
static void use_buffer(Ctx *x, Res *r) { if (r && r->dim == 0) { r->busy[r->cur] = x->batch; if (r->late_b) r->late_b = 0; } else if (r) r->last = x->batch; }
// What the GPU writes to a buffer the app cannot read (GPU_RESOURCE_WRITE_ONLY) stays on the GPU: the back end holds
// those bytes, and guest memory has them no more. gpu_wrote(): the GPU writes the buffer's current slot.
static void gpu_wrote(Res *r) { if (r && r->dim == 0 && r->held && write_only(r)) r->held[r->cur] = 1; }

// pipeline states: one for each set of shaders, layout, states, targets and topology type
typedef struct { void *vs, *ps, *gs, *il, *blend, *rast, *depth; u32 topo_type, rtv[8], dsv, samples, sample_mask; } PsoKey;
typedef struct { PsoKey key; u32 id; } PsoEntry;
static PsoEntry *psos; static u32 pso_cap, pso_count;
static u32 topo_type(u32 t) { return t == 1 ? 1 : t == 2 || t == 3 || t == 10 || t == 11 ? 2 : t >= 33 ? 4 : 3; }
static u32 blob_put(u8 *rec, u32 *at, const void *p, u32 size) { u32 o = *at; if (!p || !size) return 0; memcpy(rec + o, p, size); *at += (size + 7) & ~7u; return o; }
static u32 make_pso(Ctx *x, const PsoKey *k) {
  Shader *vs = k->vs, *ps = k->ps, *gs = k->gs; Layout *il = k->il; u32 ne = il ? il->n : 0;
  u64 bytes = 16 + 656 + 32ull * ne + ((vs->size + 7) & ~7u) + (ps ? (ps->size + 7) & ~7u : 0) + (gs ? (gs->size + 7) & ~7u : 0);
  for (u32 i = 0; i < ne; i++) bytes += strlen((char *)(uptr) * (u64 *)(il->elems + 32 * i)) + 8;
  u32 id = new_id(), root = root_signature(0);
  u8 *rec = rec_begin(GPU_R_PSO, (u32)bytes);
  u32 *h = (u32 *)rec; h[0] = id; h[1] = root; h[2] = 0; h[3] = ne;
  u8 *d = rec + 16; u32 at = 16 + 656 + 32 * ne;
  *(u64 *)(d + 8) = blob_put(rec, &at, vs->code, vs->size); *(u64 *)(d + 16) = vs->size;
  if (ps) { *(u64 *)(d + 24) = blob_put(rec, &at, ps->code, ps->size); *(u64 *)(d + 32) = ps->size; }
  if (gs) { *(u64 *)(d + 72) = blob_put(rec, &at, gs->code, gs->size); *(u64 *)(d + 80) = gs->size; }
  if (k->blend) memcpy(d + 120, ((State *)k->blend)->desc, 328); else blend_default(d + 120);
  *(u32 *)(d + 448) = k->sample_mask;
  if (k->rast) memcpy(d + 452, ((State *)k->rast)->desc, 44); else rast_default(d + 452);
  if (k->depth) memcpy(d + 496, ((State *)k->depth)->desc, 52); else depth_default(d + 496);
  for (u32 i = 0; i < ne; i++) {
    u8 *e = rec + 16 + 656 + 32 * i; memcpy(e, il->elems + 32 * i, 32);
    const char *nm = (const char *)(uptr) * (u64 *)(il->elems + 32 * i); size_t l = strlen(nm) + 1;
    memcpy(rec + at, nm, l); *(u64 *)e = at; at += ((u32)l + 7) & ~7u;
  }
  *(u64 *)(d + 552) = ne ? 16 + 656 : 0; *(u32 *)(d + 560) = ne;
  *(u32 *)(d + 572) = k->topo_type;
  u32 nrt = 0; for (u32 i = 0; i < 8; i++) { *(u32 *)(d + 580 + 4 * i) = k->rtv[i]; if (k->rtv[i]) nrt = i + 1; }
  *(u32 *)(d + 576) = nrt; *(u32 *)(d + 612) = k->dsv; *(u32 *)(d + 616) = k->samples;
  rec_end();
  if (rt_trace) rt_log("d3d11: pipeline state %u", id);
  return id;
}
static u32 pso_for(Ctx *x, const PsoKey *k) {
  u32 hsh = 2166136261u; const u8 *b = (const u8 *)k; for (size_t i = 0; i < sizeof *k; i++) hsh = (hsh ^ b[i]) * 16777619u;
  if (pso_count * 2 >= pso_cap) { // grow: the table again
    u32 cap = pso_cap ? pso_cap * 2 : 1024; PsoEntry *n = calloc(cap, sizeof *n);
    for (u32 i = 0; i < pso_cap; i++) if (psos[i].id) {
      u32 g = 2166136261u; const u8 *kb = (const u8 *)&psos[i].key; for (size_t j = 0; j < sizeof(PsoKey); j++) g = (g ^ kb[j]) * 16777619u;
      u32 at = g & (cap - 1); while (n[at].id) at = (at + 1) & (cap - 1); n[at] = psos[i];
    }
    free(psos); psos = n; pso_cap = cap;
  }
  u32 at = hsh & (pso_cap - 1);
  for (; psos[at].id; at = (at + 1) & (pso_cap - 1)) if (!memcmp(&psos[at].key, k, sizeof *k)) return psos[at].id;
  // the objects stay alive while a pipeline names them (their pointers are its key)
  ref((D11 *)k->vs); ref((D11 *)k->ps); ref((D11 *)k->gs); ref((D11 *)k->il); ref((D11 *)k->blend); ref((D11 *)k->rast); ref((D11 *)k->depth);
  psos[at].key = *k; psos[at].id = make_pso(x, k); pso_count++;
  return psos[at].id;
}
// a new batch: the back end starts it with nothing set, so everything is said again
#define SENT_ROOT (1u << 16)
static void batch_start(Ctx *x) {
  if (!x->fresh) return;
  x->pso = 0; x->topo_sent = 0; x->vb_dirty = x->ib_dirty = x->vp_dirty = x->rt_dirty = x->om_dirty = 1;
  x->tables_sent = 0; x->fresh = 0;
  // occlusion queries still counting go on counting (the fourth word: without starting again from 0)
  for (u32 i = 0; i < x->n_counting; i++) { u32 *p = emit(x, GPU_L_QUERY_BEGIN, 4), a = x->counting[i]->answer; p[0] = answer_at_id(a); p[1] = 0; p[2] = answer_place(a); p[3] = 1; }
}
// what a draw needs said before it: the pipeline state, root signature, tables, buffers, targets, viewports
// (n, inst, first: of the call, for a line; an indirect call's are the GPU's, 0 here)
enum { DRAW, DRAW_INSTANCED, DRAW_INDEXED, DRAW_INDEXED_INSTANCED, DRAW_INDIRECT, DRAW_INDEXED_INDIRECT };
static void not_drawn(Ctx *x, Shader *s, const char *what, int call, u32 n, u32 inst, u32 first) { // once a shader and call: which one, and what was drawn with it
  static const char *const name[] = {"Draw", "DrawInstanced", "DrawIndexed", "DrawIndexedInstanced", "DrawInstancedIndirect", "DrawIndexedInstancedIndirect"};
  if (s->told >> call & 1) return;
  s->told |= 1u << call;
  char d[33] = ""; for (u32 i = 0; i < 16 && s->size >= 20; i++) snprintf(d + 2 * i, 3, "%02x", s->code[4 + i]);
  rt_log("d3d11: a draw %s: shader %s, %s, topology %u, %u vertices or indices, %u instances, first %u", what, d, name[call], x->topology, n, inst, first);
}
// A draw with a geometry shader is made from points of a plain list, or from lines or triangles by any call (the back end
// joins the two shaders, and says of a geometry shader it cannot join why: docs/spec/shaders.md#a-geometry-shader-of-points
// and the two sections after it). Why this call is none of these, or 0
static const char *no_strip(Ctx *x, int call) {
  if (x->st[ST_GS].shader->prim == 2) return x->topology == 2 || x->topology == 3 ? 0 : "with a geometry shader of lines and no list or strip of them: skipped (WebGPU has no geometry stage)";
  if (x->st[ST_GS].shader->prim == 3) return x->topology == 4 || x->topology == 5 ? 0 : "with a geometry shader of triangles and no list or strip of them: skipped (WebGPU has no geometry stage)";
  if (x->topology != 1) return "with a geometry shader and no list of points: skipped (WebGPU has no geometry stage)";
  if (call != DRAW && call != DRAW_INSTANCED) return "with a geometry shader, indexed or indirect: skipped (WebGPU has no geometry stage)";
  for (u32 i = 0; x->il && i < x->il->n; i++) if (((u32 *)(x->il->elems + 32 * i))[6]) return "with a geometry shader and a vertex buffer of its instances: skipped (WebGPU has no geometry stage)";
  return 0;
}
static int prepare_draw(Ctx *x, int call, u32 n, u32 inst, u32 first) {
  Stage *vs = &x->st[0], *ps = &x->st[1];
  if (!vs->shader) { static int told; if (!told++) rt_log("d3d11: a draw without a vertex shader: skipped"); return 0; }
  if (x->topology >= 33 && x->topology <= 64) { // a list of patches of 1 to 32 control points: for a hull and a domain shader, never as triangles
    not_drawn(x, (Shader *)vs->shader, "of patches: skipped (WebGPU has no tessellation; this is its vertex shader)", call, n, inst, first);
    batch_start(x);
    // (the back end counts it: a draw of no vertices, so that an older one draws nothing either)
    if (x->topology != x->topo_sent) { emit(x, GPU_L_TOPOLOGY, 1)[0] = x->topology; x->topo_sent = x->topology; }
    memset(emit(x, GPU_L_DRAW, 4), 0, 16); return 0;
  }
  Shader *gs = x->st[ST_GS].shader; const char *no = gs ? no_strip(x, call) : 0;
  if (no) { not_drawn(x, gs, no, call, n, inst, first); return 0; }
  arena_room(x);
  batch_start(x);
  if (!(x->tables_sent & SENT_ROOT)) { x->tables_sent |= SENT_ROOT; u32 *p = emit(x, GPU_L_ROOTSIG, 2); p[0] = 0; p[1] = root_signature(0); }
  PsoKey k; memset(&k, 0, sizeof k);
  k.vs = vs->shader; k.ps = ps->shader; k.gs = gs; k.il = x->il; k.blend = x->blend; k.rast = x->rast; k.depth = x->depth; k.topo_type = topo_type(x->topology); k.sample_mask = x->sample_mask;
  for (u32 i = 0; i < x->n_rtv; i++) k.rtv[i] = x->rtv[i] ? x->rtv[i]->format : 0;
  if (x->dsv) k.dsv = x->dsv->format;
  View *any = x->n_rtv && x->rtv[0] ? x->rtv[0] : x->dsv; k.samples = any ? any->res->samples : 1;
  u32 pso = pso_for(x, &k);
  if (pso != x->pso) { emit(x, GPU_L_PSO, 1)[0] = pso; x->pso = pso; }
  if (x->topology != x->topo_sent) { emit(x, GPU_L_TOPOLOGY, 1)[0] = x->topology; x->topo_sent = x->topology; }
  for (int s = 0; s < (gs ? STAGES : ST_GS); s++) {
    Stage *st = &x->st[s];
    if (st->dirty || !st->table || t_rows(st) > st->t_rows || cbs_moved(st, st->uav, 8)) { st->table = stage_table(x, st, st->uav, 8); x->tables_sent &= ~(1 << 2 * s); }
    if (!(x->tables_sent >> 2 * s & 1)) { // (a table written in an earlier batch is still there: an arena is reused only once the batches that read it ran)
      x->tables_sent |= 1 << 2 * s; u32 *p = emit(x, GPU_L_TABLE, 4); p[0] = 0; p[1] = 2 * s; p[2] = (u32)st->table; p[3] = (u32)(st->table >> 32);
    }
    if (st->smp_dirty || !st->smp_table || s_rows(st) > st->s_rows) { st->smp_table = sampler_table(x, st); x->tables_sent &= ~(2 << 2 * s); }
    if (!(x->tables_sent >> 2 * s & 2)) {
      x->tables_sent |= 2 << 2 * s; u32 *p = emit(x, GPU_L_TABLE, 4); p[0] = 0; p[1] = 2 * s + 1; p[2] = (u32)st->smp_table; p[3] = (u32)(st->smp_table >> 32);
    }
    for (u32 i = 0; i < 14; i++) use_buffer(x, st->cb[i]);
    for (u32 i = 0; i < st->n_srv; i++) if (st->srv[i]) use_buffer(x, st->srv[i]->res);
    for (u32 i = 0; i < 8; i++) if (st->uav[i]) { use_buffer(x, st->uav[i]->res); gpu_wrote(st->uav[i]->res); }
  }
  for (u32 i = 0; i < x->n_vb && !x->vb_dirty; i++) if (x->vb[i].buf && slot_va(x->vb[i].buf) + x->vb[i].offset != x->vb_va[i]) x->vb_dirty = 1;
  if (x->vb_dirty && x->n_vb) {
    u32 *p = emit(x, GPU_L_VB, 2 + 4 * x->n_vb); p[0] = 0; p[1] = x->n_vb;
    for (u32 i = 0; i < x->n_vb; i++) {
      Res *b = x->vb[i].buf; u64 va = b ? slot_va(b) + x->vb[i].offset : 0; x->vb_va[i] = va;
      p[2 + 4 * i] = (u32)va; p[3 + 4 * i] = (u32)(va >> 32); p[4 + 4 * i] = b && x->vb[i].offset < b->bytes ? b->bytes - x->vb[i].offset : 0; p[5 + 4 * i] = x->vb[i].stride;
    }
  }
  x->vb_dirty = 0;
  for (u32 i = 0; i < x->n_vb; i++) use_buffer(x, x->vb[i].buf);
  if (x->ib && slot_va(x->ib) + x->ib_offset != x->ib_va) x->ib_dirty = 1;
  if (x->ib_dirty) {
    u32 *p = emit(x, GPU_L_IB, 4); u64 va = x->ib ? slot_va(x->ib) + x->ib_offset : 0; x->ib_va = va;
    p[0] = (u32)va; p[1] = (u32)(va >> 32); p[2] = x->ib && x->ib_offset < x->ib->bytes ? x->ib->bytes - x->ib_offset : 0; p[3] = x->ib_format;
    x->ib_dirty = 0;
  }
  use_buffer(x, x->ib);
  if (x->rt_dirty) {
    u32 *p = emit(x, GPU_L_SET_RTS, 1 + 8 * (x->n_rtv + 1)); p[0] = x->n_rtv;
    for (u32 i = 0; i < x->n_rtv; i++) { if (x->rtv[i]) memcpy(p + 1 + 8 * i, x->rtv[i]->w, 32); else memset(p + 1 + 8 * i, 0, 32); }
    if (x->dsv) memcpy(p + 1 + 8 * x->n_rtv, x->dsv->w, 32); else memset(p + 1 + 8 * x->n_rtv, 0, 32);
    x->rt_dirty = 0;
  }
  for (u32 i = 0; i < x->n_rtv; i++) if (x->rtv[i]) use_buffer(x, x->rtv[i]->res);
  if (x->vp_dirty) {
    if (x->n_vp) { u32 *p = emit(x, GPU_L_VIEWPORTS, 7); p[0] = 1; memcpy(p + 1, x->vp[0], 24); }
    // the scissor rectangle counts only when the rasterizer state says so; otherwise the whole target
    int on = x->rast && ((u32 *)((State *)x->rast)->desc)[11];
    u32 *p = emit(x, GPU_L_SCISSORS, 5); p[0] = 1;
    if (on && x->n_sc) memcpy(p + 1, x->sc[0], 16); else { p[1] = 0; p[2] = 0; p[3] = 16384; p[4] = 16384; }
    x->vp_dirty = 0;
  }
  if (x->om_dirty) {
    memcpy(emit(x, GPU_L_BLEND_FACTOR, 4), x->blend_factor, 16);
    emit(x, GPU_L_STENCIL_REF, 1)[0] = x->stencil_ref;
    x->om_dirty = 0;
  }
  return 1;
}
IMP(d3d11, Context_Draw) { CTX; if (!prepare_draw(x, DRAW, (u32)ARG(1), 1, (u32)ARG(2))) return; u32 *p = emit(x, GPU_L_DRAW, 4); p[0] = (u32)ARG(1); p[1] = 1; p[2] = (u32)ARG(2); p[3] = 0; } // (vertices, first)
IMP(d3d11, Context_DrawInstanced) { CTX; if (!prepare_draw(x, DRAW_INSTANCED, (u32)ARG(1), (u32)ARG(2), (u32)ARG(3))) return; u32 *p = emit(x, GPU_L_DRAW, 4); p[0] = (u32)ARG(1); p[1] = (u32)ARG(2); p[2] = (u32)ARG(3); p[3] = (u32)ARG(4); }
IMP(d3d11, Context_DrawIndexed) { CTX; if (!prepare_draw(x, DRAW_INDEXED, (u32)ARG(1), 1, (u32)ARG(2))) return; u32 *p = emit(x, GPU_L_DRAW_INDEXED, 5); p[0] = (u32)ARG(1); p[1] = 1; p[2] = (u32)ARG(2); p[3] = (u32)ARG(3); p[4] = 0; } // (indices, first, base vertex)
IMP(d3d11, Context_DrawIndexedInstanced) { CTX; if (!prepare_draw(x, DRAW_INDEXED_INSTANCED, (u32)ARG(1), (u32)ARG(2), (u32)ARG(3))) return; u32 *p = emit(x, GPU_L_DRAW_INDEXED, 5); p[0] = (u32)ARG(1); p[1] = (u32)ARG(2); p[2] = (u32)ARG(3); p[3] = (u32)ARG(4); p[4] = (u32)ARG(5); }
// the arguments of an indirect draw or dispatch stay on the GPU (a compute shader may have written them): the words
// name the buffer and the offset into it, from the slot it is at now. `bytes`: the arguments' size. An offset that is
// not a multiple of 4 or runs past the buffer is a call Direct3D 11's debug layer refuses: dropped, said once
static int indirect_at(Res *r, u32 off, u32 bytes, u64 *at) {
  if (!r || r->dim || (off & 3) || (u64)off + bytes > r->bytes) { static int told; if (!told++) rt_log("d3d11: an indirect call with no buffer or arguments outside it: skipped"); return 0; }
  *at = slot_off(r) + off; return 1;
}
static void draw_indirect(Ctx *x, u32 op, u64 buf, u32 off, u32 bytes) { // (buffer, offset)
  Res *r = res_of(buf); u64 at;
  if (!indirect_at(r, off, bytes, &at) || !prepare_draw(x, op == GPU_L_DRAW_INDIRECT ? DRAW_INDIRECT : DRAW_INDEXED_INDIRECT, 0, 0, 0)) return;
  at = slot_off(r) + off;   // (prepare_draw may have waited for the GPU; the slot is the same)
  u32 *p = emit(x, op, 3); p[0] = gpu_id(r); p[1] = (u32)at; p[2] = (u32)(at >> 32);
  use_buffer(x, r);
}
IMP(d3d11, Context_DrawInstancedIndirect) { CTX; draw_indirect(x, GPU_L_DRAW_INDIRECT, ARG(1), (u32)ARG(2), 16); }
IMP(d3d11, Context_DrawIndexedInstancedIndirect) { CTX; draw_indirect(x, GPU_L_DRAW_INDEXED_INDIRECT, ARG(1), (u32)ARG(2), 20); }
// stream output is not drawn (SOSetTargets), so no buffer holds what DrawAuto would draw: nothing, said once
IMP(d3d11, Context_DrawAuto) { static int told; if (!told++) rt_log("d3d11: DrawAuto: no stream output here, nothing drawn"); }
// clears: copies of the view's descriptor, as D3D12's lists carry
IMP(d3d11, Context_ClearRenderTargetView) { CTX; View *v = (View *)obj(ARG(1)); if (!v) return; u32 *p = emit(x, GPU_L_CLEAR_RTV, 12); memcpy(p, v->w, 32); memcpy(p + 8, (void *)GP(ARG(2)), 16); use_buffer(x, v->res); }
IMP(d3d11, Context_ClearDepthStencilView) { // (view, flags, depth (xmm2... the fourth argument: xmm3), stencil)
  CTX; View *v = (View *)obj(ARG(1)); if (!v) return;
  u32 *p = emit(x, GPU_L_CLEAR_DSV, 11); memcpy(p, v->w, 32); p[8] = (u32)ARG(2); { float z = FA(3); memcpy(p + 9, &z, 4); } p[10] = (u8)ARG(4); use_buffer(x, v->res);
}
static void clear_state(Ctx *x);
IMP(d3d11, Context_ClearState) { CTX; clear_state(x); }
static void clear_state(Ctx *x) {
  for (int s = 0; s < STAGES; s++) { Stage *st = &x->st[s]; hold(&st->shader, 0); set_many(st->cb, 14, 0, 14, 0, 0, 0); set_many(st->srv, 128, 0, 128, 0, &st->n_srv, 0); set_many(st->smp, 16, 0, 16, 0, &st->n_smp, 0); set_many(st->uav, 8, 0, 8, 0, 0, 0); st->dirty = st->smp_dirty = 1; }
  hold(&x->cs.shader, 0); set_many(x->cs.cb, 14, 0, 14, 0, 0, 0); set_many(x->cs.srv, 128, 0, 128, 0, &x->cs.n_srv, 0); set_many(x->cs.smp, 16, 0, 16, 0, &x->cs.n_smp, 0); set_many(x->cs_uav, 64, 0, 64, 0, &x->n_cs_uav, 0);
  for (u32 i = 0; i < 32; i++) hold(&x->vb[i].buf, 0);
  x->n_vb = 0; hold(&x->ib, 0); hold(&x->il, 0); hold(&x->blend, 0); hold(&x->rast, 0); hold(&x->depth, 0); set_targets(x, 0, 0, 0);
  x->topology = 0; x->n_vp = x->n_sc = 0; x->sample_mask = 0xFFFFFFFFu; x->stencil_ref = 0; for (int i = 0; i < 4; i++) x->blend_factor[i] = 1;
  x->vb_dirty = x->ib_dirty = x->vp_dirty = x->om_dirty = 1;
}

// ---- the bound state back (the Get methods, with which apps save and restore it): each object with a reference ----
static void give_obj(u64 out, void *o) { if (!out) return; if (o) ref(o); MP(out) = (uptr)o; }
static void get_many(void *arr, u32 cap, u32 start, u32 n, u64 out) { D11 **a = arr; if (out) for (u32 i = 0; i < n; i++) give_obj(out + PTR_SIZE * i, start + i < cap ? a[start + i] : 0); }
static void get_cbs(Cpu *c, int s, u64 firsts, u64 counts) { // (start, count, &buffers[, &first constants, &counts])
  CTX; Stage *st = stage_of(x, s); u32 start = (u32)ARG(1), n = (u32)ARG(2);
  get_many(st->cb, 14, start, n, ARG(3));
  for (u32 i = 0; i < n; i++) {
    u32 k = start + i; Res *b = k < 14 ? st->cb[k] : 0;
    if (firsts) M32(firsts + 4 * i) = b ? st->cb_first[k] : 0;
    if (counts) M32(counts + 4 * i) = b ? (st->cb_count[k] ? st->cb_count[k] : 4096) : 0;
  }
}
static void get_none(u64 out, u32 n) { if (out) memset((void *)GP(out), 0, (u64)PTR_SIZE * n); }
static void get_shader(Cpu *c, void *sh) { give_obj(ARG(1), sh); if (ARG(3)) M32(ARG(3)) = 0; } // (&shader, &class instances, &count)
IMP(d3d11, Context_VSGetConstantBuffers) { get_cbs(c, 0, 0, 0); }
IMP(d3d11, Context_PSGetConstantBuffers) { get_cbs(c, 1, 0, 0); }
IMP(d3d11, Context_CSGetConstantBuffers) { get_cbs(c, ST_CS, 0, 0); }
IMP(d3d11, Context_VSGetConstantBuffers1) { get_cbs(c, 0, ARG(4), ARG(5)); }
IMP(d3d11, Context_PSGetConstantBuffers1) { get_cbs(c, 1, ARG(4), ARG(5)); }
IMP(d3d11, Context_CSGetConstantBuffers1) { get_cbs(c, ST_CS, ARG(4), ARG(5)); }
IMP(d3d11, Context_VSGetShaderResources) { CTX; get_many(x->st[0].srv, 128, (u32)ARG(1), (u32)ARG(2), ARG(3)); }
IMP(d3d11, Context_PSGetShaderResources) { CTX; get_many(x->st[1].srv, 128, (u32)ARG(1), (u32)ARG(2), ARG(3)); }
IMP(d3d11, Context_CSGetShaderResources) { CTX; get_many(x->cs.srv, 128, (u32)ARG(1), (u32)ARG(2), ARG(3)); }
IMP(d3d11, Context_VSGetSamplers) { CTX; get_many(x->st[0].smp, 16, (u32)ARG(1), (u32)ARG(2), ARG(3)); }
IMP(d3d11, Context_PSGetSamplers) { CTX; get_many(x->st[1].smp, 16, (u32)ARG(1), (u32)ARG(2), ARG(3)); }
IMP(d3d11, Context_CSGetSamplers) { CTX; get_many(x->cs.smp, 16, (u32)ARG(1), (u32)ARG(2), ARG(3)); }
IMP(d3d11, Context_VSGetShader) { CTX; get_shader(c, x->st[0].shader); }
IMP(d3d11, Context_PSGetShader) { CTX; get_shader(c, x->st[1].shader); }
IMP(d3d11, Context_CSGetShader) { CTX; get_shader(c, x->cs.shader); }
IMP(d3d11, Context_CSGetUnorderedAccessViews) { CTX; get_many(x->cs_uav, 64, (u32)ARG(1), (u32)ARG(2), ARG(3)); }
// the stages without shaders here (hull, domain): nothing bound
IMP(d3d11, Context_GSGetShader) { CTX; get_shader(c, x->st[ST_GS].shader); }
IMP(d3d11, Context_HSGetShader) { get_shader(c, 0); }
IMP(d3d11, Context_DSGetShader) { get_shader(c, 0); }
IMP(d3d11, Context_GSGetConstantBuffers) { get_cbs(c, ST_GS, 0, 0); }
IMP(d3d11, Context_HSGetConstantBuffers) { get_none(ARG(3), (u32)ARG(2)); }
IMP(d3d11, Context_DSGetConstantBuffers) { get_none(ARG(3), (u32)ARG(2)); }
IMP(d3d11, Context_GSGetConstantBuffers1) { get_cbs(c, ST_GS, ARG(4), ARG(5)); }
IMP(d3d11, Context_HSGetConstantBuffers1) { get_none(ARG(3), (u32)ARG(2)); }
IMP(d3d11, Context_DSGetConstantBuffers1) { get_none(ARG(3), (u32)ARG(2)); }
IMP(d3d11, Context_GSGetShaderResources) { CTX; get_many(x->st[ST_GS].srv, 128, (u32)ARG(1), (u32)ARG(2), ARG(3)); }
IMP(d3d11, Context_HSGetShaderResources) { get_none(ARG(3), (u32)ARG(2)); }
IMP(d3d11, Context_DSGetShaderResources) { get_none(ARG(3), (u32)ARG(2)); }
IMP(d3d11, Context_GSGetSamplers) { CTX; get_many(x->st[ST_GS].smp, 16, (u32)ARG(1), (u32)ARG(2), ARG(3)); }
IMP(d3d11, Context_HSGetSamplers) { get_none(ARG(3), (u32)ARG(2)); }
IMP(d3d11, Context_DSGetSamplers) { get_none(ARG(3), (u32)ARG(2)); }
IMP(d3d11, Context_SOGetTargets) { get_none(ARG(2), (u32)ARG(1)); }   // (count, &buffers)
IMP(d3d11, Context_GetPredication) { give_obj(ARG(1), 0); if (ARG(2)) M32(ARG(2)) = 0; }
IMP(d3d11, Context_IAGetInputLayout) { CTX; give_obj(ARG(1), x->il); }
IMP(d3d11, Context_IAGetPrimitiveTopology) { CTX; if (ARG(1)) M32(ARG(1)) = x->topology; }
IMP(d3d11, Context_IAGetVertexBuffers) { // (start, count, &buffers, &strides, &offsets)
  CTX; u32 start = (u32)ARG(1), n = (u32)ARG(2);
  for (u32 i = 0; i < n; i++) {
    u32 k = start + i; int in = k < 32;
    if (ARG(3)) give_obj(ARG(3) + PTR_SIZE * i, in ? x->vb[k].buf : 0);
    if (ARG(4)) M32(ARG(4) + 4 * i) = in ? x->vb[k].stride : 0;
    if (ARG(5)) M32(ARG(5) + 4 * i) = in ? x->vb[k].offset : 0;
  }
}
IMP(d3d11, Context_IAGetIndexBuffer) { CTX; give_obj(ARG(1), x->ib); if (ARG(2)) M32(ARG(2)) = x->ib ? x->ib_format : 0; if (ARG(3)) M32(ARG(3)) = x->ib ? x->ib_offset : 0; } // (&buffer, &format, &offset)
IMP(d3d11, Context_OMGetRenderTargets) { CTX; get_many(x->rtv, 8, 0, (u32)ARG(1), ARG(2)); give_obj(ARG(3), x->dsv); } // (count, &views, &depth view)
// (count, &views, &depth view, first UAV slot, UAV count, &UAVs)
IMP(d3d11, Context_OMGetRenderTargetsAndUnorderedAccessViews) { CTX; get_many(x->rtv, 8, 0, (u32)ARG(1), ARG(2)); give_obj(ARG(3), x->dsv); get_many(x->st[1].uav, 8, (u32)ARG(4), (u32)ARG(5), ARG(6)); }
IMP(d3d11, Context_OMGetBlendState) { CTX; give_obj(ARG(1), x->blend); if (ARG(2)) memcpy((void *)GP(ARG(2)), x->blend_factor, 16); if (ARG(3)) M32(ARG(3)) = x->sample_mask; } // (&state, factor[4], &mask)
IMP(d3d11, Context_OMGetDepthStencilState) { CTX; give_obj(ARG(1), x->depth); if (ARG(2)) M32(ARG(2)) = x->stencil_ref; }
IMP(d3d11, Context_RSGetState) { CTX; give_obj(ARG(1), x->rast); }
// (&count, rectangles): without rectangles, how many are set; with them, at most *count, the rest zeros
IMP(d3d11, Context_RSGetViewports) {
  CTX; u64 pn = ARG(1), out = ARG(2); if (!pn) return;
  if (!out) { M32(pn) = x->n_vp; return; }
  u32 n = M32(pn); for (u32 i = 0; i < n; i++) { if (i < x->n_vp) memcpy((void *)GP(out + 24ull * i), x->vp[i], 24); else memset((void *)GP(out + 24ull * i), 0, 24); }
}
IMP(d3d11, Context_RSGetScissorRects) {
  CTX; u64 pn = ARG(1), out = ARG(2); if (!pn) return;
  if (!out) { M32(pn) = x->n_sc; return; }
  u32 n = M32(pn); for (u32 i = 0; i < n; i++) { if (i < x->n_sc) memcpy((void *)GP(out + 16ull * i), x->sc[i], 16); else memset((void *)GP(out + 16ull * i), 0, 16); }
}

// ---- copies and the CPU's writes ----
// buffer_home(): the app wrote [lo, hi) of a buffer's current slot, so the back end takes them from guest memory again
// (GPU_L_BUFFER_HOME): a buffer whose writes are reported (what the back end sent of them is old), or a slot the GPU
// wrote (gpu_wrote: what the back end holds of them is old). With `keep` the app is about to write only some of the
// bytes of a slot the GPU wrote, and what the GPU wrote comes back into guest memory first (the report of the write
// itself comes after it, without keep: Unmap).
static void buffer_home(Ctx *x, Res *r, u32 lo, u32 hi, int keep) {
  int held = r->held && r->held[r->cur];
  if (!held && (keep || !reported(r))) return;
  u64 a = slot_off(r) + lo;
  u32 *p = emit(x, GPU_L_BUFFER_HOME, 6); p[0] = gpu_id(r); p[1] = (u32)a; p[2] = (u32)(a >> 32); p[3] = hi - lo; p[4] = 0; p[5] = keep && held;
  if (keep && held) { write_waits++; ctx_finish(x); }
  if (held && (keep || (!lo && hi >= r->bytes))) r->held[r->cur] = 0;
}
// ---- default vertex and index buffers that move to the slabs ----
// A default vertex or index buffer of more than SMALL_MOST has one slot of its own: most are written once, when they are
// made. An app may also write one again and again, with a draw after each write (UpdateSubresource). The second write of a batch then
// finds the slot in use by words not sent yet, and the CPU would wait for the GPU at every write. So a buffer of
// up to 64 KiB with no other use (no view, no stream output, no misc flag) moves to the slabs the first time it would
// wait, and has a slot from there at each such write, as a default constant buffer does. Its own memory is let go as a
// destroyed buffer's is: the words before go on reading it. A draw finds the new place by itself: it compares where its
// buffers are with where it last said they were.
// What moved buffers may hold so: MOVED_MOST of slots let go that the GPU may still read. At that the CPU waits for the
// oldest batch among them (moved_room), so an app that writes 64 KiB a thousand times in a batch does not fill the memory
#define MOVED_MOST (16ull << 20)
static int can_move(Res *r) { return r->usage == 0 && r->bind && !(r->bind & ~3u) && !r->misc && r->slot_bytes <= SLOT_MAX; }
static void moved_room(Ctx *x, u32 bytes) {
  for (int waited = 0;; waited = 1) {
    pthread_mutex_lock(&pool.lock);
    pool_retire(x);
    int full = pool.gn && pool.moved_gone + bytes > MOVED_MOST; u32 b = full ? pool.gone[pool.g0].batch : 0;
    pthread_mutex_unlock(&pool.lock);
    if (!full || (b == x->batch && !x->words.n)) return;   // (a batch with no words yet is not one to wait for)
    if (!waited) { waits++; write_waits++; }
    if (b == x->batch) ctx_flush(x);
    if (batch_busy(x, b)) rt_gpu_wait_read(x->batch_head[b & 4095]);
  }
}
static u64 move_to_slabs(Ctx *x, Res *r, int keep) {
  Slot s = pool_take(x, pool_kind(r), r->slot_bytes);
  if (keep) memcpy((void *)GP(s.va), (void *)GP(slot_va(r)), r->bytes);
  end_after_words(r->o.id); bury((void *)(uptr)r->mem); own_less((u64)r->slot_bytes * r->slots); own_count(r, -1);
  r->pooled = r->moved = 1; r->slots = 1; r->cur = 0; r->mem = s.va; r->slab = s.slab; r->run = s.run; r->busy[0] = 0; r->held[0] = 0; pool.moved++;
  if (rt_trace) rt_log("d3d11: buffer %u %u bytes moves to the slabs", r->o.id, r->bytes);
  return r->mem;
}
// ---- default buffers with more slots than one ----
// Most default buffers are written once: a game's models and what it streams in. One slot is enough for those, and it is
// all their memory, here and on the GPU (Gothic 1 Remake: 13,616 of them, 381 MiB, in the first minute of its world; with
// two slots each 766). One that the CPU writes while the GPU may still read it, and that cannot move to the slabs, gets
// two then: a new resource for the back end, and its old memory is let go as a destroyed buffer's is.
// And twice as many, the same way, each time all of them are in use at such a write, while they are SLOTS_MOST bytes
// at most: then the CPU does not wait for the back end to write a small buffer many times a frame. At the limit, and
// for a buffer of more than a quarter of it, which keeps its two, it waits for the slot used longest ago.
// (That game writes one of 64 KiB, which shaders read through a view, about 21 times a frame, with work that uses it
// after each write. With two slots every second write waited until the back end had read the words before, and sent the
// batch for it: 10.4 waits a frame, 8 to 11 ms on the thread that makes the Direct3D calls, and 11.7 batches. With up
// to 2 MiB, 32 slots of that buffer: 0.4 waits and 1.7 batches a frame, and the buffers' own memory 473.3 MiB, not 463.1)
#define SLOTS_MOST (2u << 20)
static u32 second_slots, more_slots_n;   // (SW_D3D11_STATS) the buffers that got a second slot; the times one got more than two
// (0: at the limit, or no memory for more: the buffer is as it was)
static int more_slots(Res *r, int keep) {
  u32 slots = r->slots * 2;
  if (r->slots > 1 && (r->usage != 0 || (u64)r->slot_bytes * slots > SLOTS_MOST)) return 0;
  size_t n = (size_t)r->slot_bytes * slots; u8 *m = aligned_alloc(256, n);
  if (!m) return 0;
  if (keep) memcpy(m, (void *)GP(slot_va(r)), r->bytes);
  memset(m + (keep ? r->bytes : 0), 0, n - (keep ? r->bytes : 0));
  end_after_words(r->o.id); bury((void *)(uptr)r->mem); own_count(r, -1); own_less((u64)r->slot_bytes * r->slots);
  if (r->slots == 1) second_slots++; else more_slots_n++;
  r->o.id = new_id(); r->slots = slots; r->cur = 0; r->mem = (uptr)m;
  free(r->busy); free(r->held); r->busy = calloc(slots, 4); r->held = calloc(slots, 1);
  pthread_mutex_lock(&pool.lock); own_bytes += n; if (own_bytes > own_most) own_most = own_bytes; pthread_mutex_unlock(&pool.lock); own_count(r, 1);
  res_record(r);
  if (rt_trace) rt_log("d3d11: buffer %u %u bytes gets %u slots", r->o.id, r->bytes, slots);
  return 1;
}
// the buffer's next slot, free of the GPU; `keep`: with the current slot's bytes. One with slots from the slabs: a slot from the
// slabs, which is not waited for (one it has not had is reported whole: here with `keep`, else by the write that follows)
static u64 rename_buffer(Ctx *x, Res *r, int keep) {
  r->cleared = 0;
  if (r->moved) moved_room(x, r->slot_bytes);
  if (r->pooled) {
    Slot old = {r->mem, r->slab, r->run}, s = pool_take(x, pool_kind(r), r->slot_bytes);
    if (keep && (old.va || r->init)) memcpy((void *)GP(s.va), old.va ? (void *)GP(old.va) : r->init, r->bytes);   // (no slot before: its initial data)
    else if (keep) memset((void *)GP(s.va), 0, r->bytes);
    if (old.va) pool_give(r, 1); else pool.slotted++;
    if (r->init) { free(r->init); r->init = 0; mem_add(&mem.init, -(s64)r->bytes); }
    r->mem = s.va; r->slab = s.slab; r->run = s.run; r->busy[0] = 0; r->held[0] = 0;
    return r->mem;
  }
  if (!r->mem) res_ready(r);
  u32 k = (r->cur + 1) % r->slots;
  if (slot_busy(x, r, k)) {   // (the slot used longest ago: the others are in use too)
    if (can_move(r)) return move_to_slabs(x, r, keep);
    if (more_slots(r, keep)) return slot_va(r);
    wait_write(x, r, k);
  }
  if (keep && k != r->cur) memcpy((void *)GP(r->mem + (u64)k * r->slot_bytes), (void *)GP(slot_va(r)), r->bytes);
  r->cur = k; r->busy[k] = 0;
  return slot_va(r);
}
// (resource, subresource, box, data, row pitch, depth pitch)
IMP(d3d11, Context_UpdateSubresource) {
  CTX; Res *r = res_of(ARG(1)); u32 sub = (u32)ARG(2); u64 box = ARG(3), src = ARG(4);
  if (!r || !src) return;
  if (r->dim == 0) {
    u32 lo = box ? M32(box) : 0, hi = box ? M32(box + 12) : r->bytes; if (hi > r->bytes) hi = r->bytes; if (lo >= hi) return;
    u64 at = slot_va(r);
    int whole = !lo && hi >= r->bytes, stay = (!r->pooled && r->slots < 2 && r->usage != 0) || (!whole && ((r->held && r->held[r->cur]) || batch_busy(x, r->cleared)));   // (a held slot's other bytes are on the GPU, and a clear's are still to be written: no other slot has them)
    int moved = 0;   // (a slot moved to with the old one's bytes: all of it is written)
    if (slot_busy(x, r, r->cur)) { if (stay) wait_write(x, r, r->cur); else { at = rename_buffer(x, r, !whole); moved = 1; } }
    memcpy((void *)GP(at + lo), (void *)GP(src), hi - lo);
    if (moved) buffer_home(x, r, 0, r->bytes, 0); else buffer_home(x, r, lo, hi, 0);
    return;
  }
  ctx_flush(x); // the words before see the old texels
  u32 mip = sub % r->mips, layer = sub / r->mips;
  u32 x0 = box ? M32(box) : 0, y0 = box ? M32(box + 4) : 0, z0 = box ? M32(box + 8) : 0;
  u32 w = box ? M32(box + 12) - x0 : mip_size(r->width, mip), h = box ? M32(box + 16) - y0 : mip_size(r->height, mip), d = box ? M32(box + 20) - z0 : r->dim == 3 ? mip_size(r->depth, mip) : 1;
  if (!w || !h || !d) return;
  write_texture(r, mip, layer, x0, y0, z0, w, h, d, src, (u32)ARG(5), (u32)ARG(6));
}
IMP(d3d11, Context_UpdateSubresource1) { imp_d3d11_Context_UpdateSubresource(c); } // (..., copy flags): DISCARD and NO_OVERWRITE are hints
static void copied_into(Ctx *x, Res *r, int sub);   // (a texture polled without waiting: its read back asked for)
IMP(d3d11, Context_CopyResource) { // (dst, src)
  CTX; Res *d = res_of(ARG(1)), *s = res_of(ARG(2)); if (!d || !s) return;
  if (d->dim == 0 && s->dim == 0) {
    if (batch_busy(x, d->busy[d->cur]) && (d->pooled || d->slots > 1) && d->busy[d->cur] != x->batch) rename_buffer(x, d, 0);
    u64 a = slot_off(d), b = slot_off(s), n = d->bytes < s->bytes ? d->bytes : s->bytes;   // (before the words: a first slot is reported)
    gpu_wrote(d); count_copy(d);
    u32 *p = emit(x, GPU_L_COPY_BUFFER, 8);
    p[0] = gpu_id(d); p[1] = (u32)a; p[2] = (u32)(a >> 32); p[3] = gpu_id(s); p[4] = (u32)b; p[5] = (u32)(b >> 32); p[6] = (u32)n; p[7] = 0;
  } else { u32 *p = emit(x, GPU_L_COPY_RESOURCE, 2); p[0] = d->o.id; p[1] = s->o.id; }
  use_buffer(x, d); use_buffer(x, s); late_use(x, d); late_use(x, s);
  copied_into(x, d, -1);
}
// (dst, dst subresource, x, y, z, src, src subresource, box)
IMP(d3d11, Context_CopySubresourceRegion) {
  CTX; Res *d = res_of(ARG(1)), *s = res_of(ARG(6)); u64 box = ARG(8); if (!d || !s) return;
  if (d->dim == 0 && s->dim == 0) {
    u32 lo = box ? M32(box) : 0, hi = box ? M32(box + 12) : s->bytes, to = (u32)ARG(3);
    u64 a = slot_off(d) + to, b = slot_off(s) + lo, n = hi - lo;
    gpu_wrote(d); count_copy(d);
    u32 *p = emit(x, GPU_L_COPY_BUFFER, 8);
    p[0] = gpu_id(d); p[1] = (u32)a; p[2] = (u32)(a >> 32); p[3] = gpu_id(s); p[4] = (u32)b; p[5] = (u32)(b >> 32); p[6] = (u32)n; p[7] = 0;
  } else { // texture to texture: D3D12's locations by subresource (type 0), and the box
    u32 *p = emit(x, GPU_L_COPY_TEXTURE, 30); memset(p, 0, 4 * 30);
    p[0] = d->o.id; p[1] = 0; p[2] = (u32)ARG(2); p[10] = (u32)ARG(3); p[11] = (u32)ARG(4); p[12] = (u32)ARG(5);
    p[13] = s->o.id; p[14] = 0; p[15] = (u32)ARG(7);
    if (box) { p[23] = 1; for (int i = 0; i < 6; i++) p[24 + i] = M32(box + 4 * i); }
  }
  use_buffer(x, d); use_buffer(x, s); late_use(x, d); late_use(x, s);
  if (d->dim) copied_into(x, d, (int)(u32)ARG(2));
}
IMP(d3d11, Context_CopySubresourceRegion1) { imp_d3d11_Context_CopySubresourceRegion(c); }
// (dst, dst subresource, src, src subresource, format): the back end resolves in a render pass (WebGPU's resolve target)
IMP(d3d11, Context_ResolveSubresource) {
  CTX; Res *d = res_of(ARG(1)), *s = res_of(ARG(3)); if (!d || !s) return;
  u32 *p = emit(x, GPU_L_RESOLVE, 5); p[0] = d->o.id; p[1] = (u32)ARG(2); p[2] = s->o.id; p[3] = (u32)ARG(4); p[4] = (u32)ARG(5);
  use_buffer(x, d); use_buffer(x, s);
}
IMP(d3d11, Context_DiscardResource) {}
IMP(d3d11, Context_DiscardView) {}
IMP(d3d11, Context_DiscardView1) {}
// (shader resource view): the view's levels below its first, each from the one above (the back end's box filter)
IMP(d3d11, Context_GenerateMips) {
  CTX; View *v = (View *)obj(ARG(1)); if (!v || v->o.kind != K_SRV || !v->res->dim) return;
  Res *r = v->res; u32 first = v->w[4], mips = v->w[5] > r->mips - first ? r->mips - first : v->w[5];
  if (mips < 2) return;
  u32 *p = emit(x, GPU_L_GENERATE_MIPS, 6); p[0] = r->o.id; p[1] = v->format; p[2] = first; p[3] = mips;
  p[4] = r->dim == 3 ? 0 : v->w[6]; p[5] = r->dim == 3 ? 1 : v->w[7] ? v->w[7] : 1;
  use_buffer(x, r);
}
// (view, values[4]): a buffer's view is filled in guest memory, in order with the GPU's work (GPU_L_MEM_FILL, or for an
// element of several different words its first element written and then copied over the rest, doubling); a
// texture's by the back end (GPU_L_CLEAR_UAV)
static float f32_of(u32 b) { float f; memcpy(&f, &b, 4); return f; }
static void clear_uav(Ctx *x, View *v, u64 values, int is_float) {
  if (!v || v->o.kind != K_UAV) return;
  u32 val[4]; memcpy(val, (void *)GP(values), 16);
  Res *r = v->res;
  if (r->dim == 0) {
    u32 e = v->w[6] ? v->w[6] : 4, words = e / 4 ? e / 4 : 1, block, fbytes = fmt_bytes(v->format, &block);
    // the element's words: a raw or structured view repeats the first value; a typed one has one value a component
    u32 pat[4], comps = v->format && !(v->w[7] & 1) && !(r->misc & 0x40) ? (fbytes >= 4 ? fbytes / 4 : 1) : 1;
    int is_int = (v->format >= 3 && v->format <= 4) || v->format == 7 || v->format == 8 || v->format == 12 || v->format == 14 || v->format == 17 || v->format == 18 || v->format == 42 || v->format == 43;
    for (u32 i = 0; i < 4; i++) { u32 k = comps > 1 && i < comps ? i : 0; pat[i] = is_float && is_int ? (u32)(s32)f32_of(val[k]) : val[k]; }
    if (fbytes < 4 && v->format) { static int told; if (!told++) rt_log("d3d11: ClearUnorderedAccessView of a buffer of %u-byte elements: filled with whole words", fbytes); }
    u64 at = slot_va(r) + (u64)v->first * e, n = (u64)v->count * e;
    if (at + n > r->mem + (u64)(r->cur + 1) * r->slot_bytes) n = r->mem + (u64)(r->cur + 1) * r->slot_bytes - at;
    if (!n) return;
    int same = 1; for (u32 i = 1; i < words && i < 4; i++) if (pat[i] != pat[0]) same = 0;
    batch_start(x);
    if (same) { u32 *p = emit(x, GPU_L_MEM_FILL, 5); p[0] = (u32)at; p[1] = (u32)(at >> 32); p[2] = (u32)n; p[3] = (u32)(n >> 32); p[4] = pat[0]; }
    else {
      arena_room(x); u32 *src = arena(x, 16); memcpy(src, pat, 16); u64 sa = (uptr)src;
      u32 *p = emit(x, GPU_L_MEM_COPY, 6); p[0] = (u32)at; p[1] = (u32)(at >> 32); p[2] = (u32)sa; p[3] = (u32)(sa >> 32); p[4] = e < 16 ? e : 16; p[5] = 0;
      for (u64 done = e; done < n; done *= 2) {
        u64 m = done < n - done ? done : n - done, to = at + done;
        p = emit(x, GPU_L_MEM_COPY, 6); p[0] = (u32)to; p[1] = (u32)(to >> 32); p[2] = (u32)at; p[3] = (u32)(at >> 32); p[4] = (u32)m; p[5] = (u32)(m >> 32);
      }
    }
    use_buffer(x, r); r->cleared = x->batch;
    return;
  }
  u32 *p = emit(x, GPU_L_CLEAR_UAV, 13); memcpy(p, v->w, 32); memcpy(p + 8, val, 16); p[12] = (u32)is_float;
  use_buffer(x, r);
}
IMP(d3d11, Context_ClearUnorderedAccessViewUint) { CTX; clear_uav(x, (View *)obj(ARG(1)), ARG(2), 0); }
IMP(d3d11, Context_ClearUnorderedAccessViewFloat) { CTX; clear_uav(x, (View *)obj(ARG(1)), ARG(2), 1); }
// (view, colour[4], rectangles, count): the whole of a render target or unordered access view, as their own clears do;
// a clear of some rectangles only is not done (said once)
IMP(d3d11, Context_ClearView) {
  CTX; View *v = (View *)obj(ARG(1)); if (!v || !ARG(2)) return;
  if (ARG(3) && (u32)ARG(4)) { static int told; if (!told++) rt_log("d3d11: ClearView of rectangles: not done"); return; }
  if (v->o.kind == K_RTV) { u32 *p = emit(x, GPU_L_CLEAR_RTV, 12); memcpy(p, v->w, 32); memcpy(p + 8, (void *)GP(ARG(2)), 16); use_buffer(x, v->res); }
  else if (v->o.kind == K_UAV) clear_uav(x, v, ARG(2), 1);
}

// A texture's subresource: its level, slice and size, and its memory of its own (made at the first Map)
typedef struct { u32 mip, layer, w, h, d, pitch, rows, block; } Sub;
static Sub sub_of(Res *r, u32 sub) {
  Sub s; u32 bpe = fmt_bytes(r->format, &s.block);
  s.mip = sub % r->mips; s.layer = sub / r->mips;
  s.w = mip_size(r->width, s.mip); s.h = mip_size(r->height, s.mip); s.d = r->dim == 3 ? mip_size(r->depth, s.mip) : 1;
  s.pitch = ((s.w + s.block - 1) / s.block * bpe + 15) & ~15u; s.rows = (s.h + s.block - 1) / s.block;
  if (!r->maps[sub]) { size_t n = (size_t)s.pitch * s.rows * s.d; r->maps[sub] = (uptr)aligned_alloc(256, n); memset((void *)(uptr)r->maps[sub], 0, n); mem_add(&mem.maps[r->usage == 3 ? 0 : 1], n); }
  return s;
}
static u64 maps_bytes(Res *r) {   // (SW_D3D11_STATS) a texture's memory for Map
  u64 n = 0;
  for (u32 i = 0; i < subs_of(r); i++) if (r->maps[i]) { u32 block, bpe = fmt_bytes(r->format, &block), mip = i % r->mips, w = mip_size(r->width, mip), h = mip_size(r->height, mip);
    n += (u64)(((w + block - 1) / block * bpe + 15) & ~15u) * ((h + block - 1) / block) * (r->dim == 3 ? mip_size(r->depth, mip) : 1); }
  return n;
}
static u64 tex_bytes(Res *r) {   // (SW_D3D11_STATS) a texture's texels on the GPU, all its subresources
  u32 block, bpe = fmt_bytes(r->format, &block); u64 n = 0;
  for (u32 m = 0; m < r->mips; m++) { u32 w = mip_size(r->width, m), h = mip_size(r->height, m);
    n += (u64)((w + block - 1) / block) * bpe * ((h + block - 1) / block) * (r->dim == 3 ? mip_size(r->depth, m) : r->depth); }
  return n * (r->samples ? r->samples : 1);
}
static u32 subs_of(Res *r) { return r->mips * (r->dim == 3 ? 1 : r->depth); }
// A subresource read back into its memory (GPU_R_READ_TEXTURE: a 2D one of uncompressed texels), after the work
// recorded so far. Its place in the ring and the batch after it are kept (r->reads: head, batch, asked), so a Map can
// tell whether it is done (read_due) and whether work since used the texture (r->last: then it asks again).
static void ask_read(Ctx *x, Res *r, u32 sub) {
  Sub s = sub_of(r, sub);
  if (!r->reads) r->reads = calloc(subs_of(r), 12);
  ctx_flush(x);
  if (r->dim == 2 && s.block == 1) { u32 wd[8] = {r->o.id, s.mip, s.layer, s.w, s.h, s.pitch, (u32)r->maps[sub], (u32)(r->maps[sub] >> 32)}; rec_words(GPU_R_READ_TEXTURE, wd, 8); }
  u32 *rd = r->reads + 3 * sub; rd[0] = __atomic_load_n(&ring[GPU_H_HEAD], __ATOMIC_ACQUIRE); rd[1] = x->batch; rd[2] = 1;
}
// The texels are there once the back end has moved past the record, but a Map is done only when all that was asked of
// guest memory before it is settled too: the GPU has then run the work before the copy, and a program finds the answers
// of the queries that ended there. (It went by the texels alone. The answers were there when the app had to wait, and not
// when the back end had passed the record before the app looked, as on a machine with other work.) A place between the
// settled word and the head is still to come; any other is behind, one from 4 GiB of the ring ago too.
static int read_due(u32 at) { u32 now = rt_gpu_settled(); return at - now - 1u < __atomic_load_n(&ring[GPU_H_HEAD], __ATOMIC_ACQUIRE) - now; }
// A Map of the subresource while a read of it is due: it waits for that read, or (no_wait) says 1. One that only writes
// does so too: the read's bytes would land on what the program writes.
static int texture_due(Res *r, u32 sub, int no_wait) {
  u32 *rd = r->reads ? r->reads + 3 * sub : 0;
  if (!rd || !rd[2] || !read_due(rd[0])) return 0;
  if (no_wait) { rt_clock_host_busy(); return 1; }
  rt_gpu_wait_settled(rd[0]); waits++;
  return 0;
}
// Map for reading: the read asked for before, if no work used the texture since, else one asked now. Waiting: until
// it is done. Without waiting (D3D11_MAP_FLAG_DO_NOT_WAIT, as a game polls a measurement of a frame
// before): 1 (DXGI_ERROR_WAS_STILL_DRAWING) until then. A texture mapped once for reading has its read asked for at each
// copy into it (copied_into): a game that copies a frame's measurement and maps it a frame later finds it there, or waits
// for that frame's work and not for what it recorded since (Metro Exodus, whose render thread waited 84 % of the time).
static int texture_read(Ctx *x, Res *r, u32 sub, int no_wait) {
  u32 *rd = r->reads ? r->reads + 3 * sub : 0;
  if (!rd || !rd[2] || (s32)(r->last - rd[1]) >= 0) ask_read(x, r, sub);
  r->polled = 1;
  return texture_due(r, sub, no_wait);
}
static void copied_into(Ctx *x, Res *r, int sub) {
  if (!r || r->dim == 0 || !r->polled) return;
  if (sub >= 0) ask_read(x, r, (u32)sub); else for (u32 i = 0; i < subs_of(r); i++) ask_read(x, r, i);
}
// (resource, subresource, type, flags, D3D11_MAPPED_SUBRESOURCE {data, row pitch, depth pitch}): types 1 read, 2 write,
// 3 read and write, 4 write with DISCARD, 5 write with NO_OVERWRITE
IMP(d3d11, Context_Map) {
  CTX; Res *r = res_of(ARG(1)); u32 sub = (u32)ARG(2), type = (u32)ARG(3); u64 out = ARG(5);
  if (!r) { RET(E_INVALIDARG); return; }
  if (r->dim == 0) {
    u64 at;
    // DISCARD: another slot; one from the slabs where it is when no batch the GPU may still run used it
    if (type == 4 && r->pooled) at = r->mem && !batch_busy(x, r->busy[0]) ? r->mem : rename_buffer(x, r, 0);
    else if (type == 4 && r->slots > 1) at = rename_buffer(x, r, 0);
    else {
      at = slot_va(r);
      if (type == 4) { if (slot_busy(x, r, r->cur)) wait_write(x, r, r->cur); }
      else if (type != 1 && r->held && r->held[r->cur]) buffer_home(x, r, 0, r->bytes, 1);   // (it writes some bytes, which ones is not known: all of them are in guest memory first)
      else if (type != 5) { // the GPU's writes are there, its reads done: those of the batch that used the buffer last, and of no later one
        int rd = type == 1, due = rd ? slot_due(x, r, r->cur) : slot_busy(x, r, r->cur), no_wait = (ARG(4) & 0x100000) != 0;   // D3D11_MAP_FLAG_DO_NOT_WAIT
        if (type != 2) count_read(r, no_wait, due);
        if (due && no_wait) { ctx_flush(x); rt_clock_host_busy(); RET(DXGI_ERROR_WAS_STILL_DRAWING); return; }
        if (due) {
          double from = stats_on && type != 2 ? host_now_us() : 0;
          slot_wait(x, r, r->cur, rd);
          if (from) reads.waited += host_now_us() - from;
        }
      }
    }
    if (type != 1) r->wmapped = 1;   // (what it writes is reported at Unmap, once it is written)
    if (type >= 4) dvb_write(r, type);
    if (out) { MP(out) = at; M32(out + PTR_SIZE) = r->bytes; M32(out + PTR_SIZE + 4) = r->bytes; }
    RET(S_OK); return;
  }
  // a texture: memory of its own for the subresource; reading it back from the GPU first
  if (sub >= subs_of(r)) { RET(E_INVALIDARG); return; }
  Sub s = sub_of(r, sub);
  int no_wait = (ARG(4) & 0x100000) != 0;   // D3D11_MAP_FLAG_DO_NOT_WAIT
  if (type == 1 || type == 3 ? texture_read(x, r, sub, no_wait) : texture_due(r, sub, no_wait)) { RET(DXGI_ERROR_WAS_STILL_DRAWING); return; }
  if (out) { MP(out) = r->maps[sub]; M32(out + PTR_SIZE) = s.pitch; M32(out + PTR_SIZE + 4) = s.pitch * s.rows; }
  RET(S_OK);
}
IMP(d3d11, Context_Unmap) { // (resource, subresource): a buffer's write is reported; a texture's written memory goes to the GPU
  CTX; Res *r = res_of(ARG(1)); u32 sub = (u32)ARG(2);
  if (r && r->dim == 0) { if (r->wmapped) { r->wmapped = 0; buffer_home(x, r, 0, r->bytes, 0); } return; }
  if (!r || !r->maps[sub] || !(r->cpu & 0x10000)) return; // D3D11_CPU_ACCESS_WRITE
  ctx_flush(x);
  u32 mip = sub % r->mips, layer = sub / r->mips, block, bpe = fmt_bytes(r->format, &block);
  u32 w = mip_size(r->width, mip), h = mip_size(r->height, mip), d = r->dim == 3 ? mip_size(r->depth, mip) : 1;
  u32 pitch = ((w + block - 1) / block * bpe + 15) & ~15u;
  write_texture(r, mip, layer, 0, 0, 0, w, h, d, r->maps[sub], pitch, pitch * ((h + block - 1) / block));
}

// queries: an occlusion query's Begin and End bracket its draws on the GPU (heap: the query's id, index 0), and its
// End has the count resolved into the query's buffer
IMP(d3d11, Context_Begin) {
  CTX; Query *q = (Query *)obj(ARG(1)); if (!q || !q->answer || q->type == 2) return;   // (a timestamp has no Begin)
  u32 *p = emit(x, GPU_L_QUERY_BEGIN, 3); p[0] = answer_at_id(q->answer); p[1] = 0; p[2] = answer_place(q->answer);
  u32 i = 0; while (i < x->n_counting && x->counting[i] != q) i++;
  if (i == x->n_counting && i < 16) x->counting[x->n_counting++] = q;
}
IMP(d3d11, Context_End) {
  CTX; Query *q = (Query *)obj(ARG(1)); if (!q) return;
  if (q->type == 2) {   // in nanoseconds, the disjoint query's frequency
    if (q->answer) { u32 *p = emit(x, GPU_L_TIMESTAMP, 3); p[0] = answer_at_id(q->answer); p[1] = 8 * answer_place(q->answer); p[2] = 0; }
    else q->t = (u64)host_now_us() * 1000;
  } else if (q->answer) {
    for (u32 i = 0; i < x->n_counting; i++) if (x->counting[i] == q) { x->counting[i] = x->counting[--x->n_counting]; break; }
    u32 id = answer_at_id(q->answer), k = answer_place(q->answer), *p = emit(x, GPU_L_QUERY_END, 3); p[0] = id; p[1] = 0; p[2] = k;
    p = emit(x, GPU_L_QUERY_RESOLVE, 7); p[0] = id; p[1] = 0; p[2] = k; p[3] = 1; p[4] = id; p[5] = 8 * k; p[6] = 0;
  }
  // done with the batch that holds its End. A batch with no words is never sent (ctx_flush), so a query ended on
  // one (a fence: an event query with nothing drawn since the last flush) waits for what was sent before it;
  // otherwise GetData would answer S_FALSE for ever (ezEngine's fence did, polling it in a loop)
  // (an event waits for all of its batch: see answer_at)
  q->done = x->words.n ? x->batch : x->batch - 1; q->at = x->words.n && q->type != 0 ? x->words.n : ~0u; q->asks = (GpuAsks){0};
}
static u64 early_asks, ask_sleeps;   // (SW_D3D11_STATS) GetData before the answer was there; those that slept for it
IMP(d3d11, Context_GetData) { // (query, data, size, flags): D3D11_ASYNC_GETDATA_DONOTFLUSH is 1
  CTX; Query *q = (Query *)obj(ARG(1)); u64 d = ARG(2); u32 n = (u32)ARG(3);
  if (!q) { RET(E_INVALIDARG); return; }
  // not done: on a virtual clock the thread that asks again in a loop waits for the host, not for time (process.c)
  if (answer_due(x, q->done, q->at)) {
    if (q->done == x->batch && !(ARG(4) & 1)) ctx_flush(x);
    rt_clock_host_busy(); early_asks++;
    // (a loop that only asks sleeps here. In a batch not sent, with DONOTFLUSH, nothing is on its way to sleep for)
    if (q->done == x->batch || !rt_gpu_asked_again(&q->asks, answer_at(x, q->done, q->at))) { RET(S_FALSE); return; }
    ask_sleeps++;
    if (answer_due(x, q->done, q->at)) { RET(S_FALSE); return; }
  }
  q->asks = (GpuAsks){0};
  if (d && n) {
    memset((void *)GP(d), 0, n);
    u64 count = q->answer && q->done ? answer_of(q->answer) : 0;   // (never ended: nothing yet)
    switch (q->type) {
    case 0: M32(d) = 1; break;                                         // event: done
    case 1: if (n >= 8) M64(d) = count; break;                        // occlusion: the samples that passed
    case 5: case 7: M32(d) = count != 0; break;                       // predicate: something passed
    case 2: if (n >= 8) M64(d) = q->answer ? count : q->t; break;        // timestamp
    case 3: if (n >= 16) { M64(d) = 1000000000ull; M32(d + 8) = 0; } break; // disjoint: the frequency, not disjoint
    default: break;                                                   // statistics: zeros
    }
  }
  RET(S_OK);
}

// ---- the swap chain's present (dxgi_swapchain.c): the context's words first ----
static void stats_frame(void);
void rt_d3d11_present(void) { if (the_ctx) ctx_flush(the_ctx); frames++; free_buried(); stats_frame(); }

// ---- SW_D3D11_STATS=1: what buffers cost and how often the context waited for the GPU, at the end and each 1,000
// frames (memory: all the program's, the module's memory)
static u64 waits_at; static u64 most_waits; static void (*exit_next)(void);
static void stats_line(void) {
  pthread_mutex_lock(&pool.lock);
  rt_log("d3d11: memory: %.1f MiB; buffers: %.1f MiB of guest memory of their own (%.1f at most), %u got a second slot (more than two %u times); buffers in slabs: %u made (%u dynamic vertex and index buffers), %u moved there, %u given a slot, "
         "%u slots held, %u free, %u let go: %.1f MiB in %u slabs; tables: %u arenas of 4 MiB; waits for the GPU: %llu (%llu to write a buffer) in %u frames, %llu in the most",
         rt_memory_end() / 1048576.0, own_bytes / 1048576.0, own_most / 1048576.0, second_slots, more_slots_n, pool.made, pool.made_dyn, pool.moved, pool.slotted, pool.in_use, pool.n_free, pool.gn, pool.bytes / 1048576.0, pool.n_slab, the_ctx ? the_ctx->n_arenas : 0,
         (unsigned long long)waits, (unsigned long long)write_waits, frames, (unsigned long long)most_waits);
  pthread_mutex_unlock(&pool.lock);
  // where the program's memory is: the heap functions', VirtualAlloc's and the file mappings' (kernel32.c), and Direct3D
  // 11's own by kind (buffers by usage: their slots' bytes for the bytes the app asked for, the buffers)
  RtMemCensus m; rt_memory_census(&m);
  const double M = 1048576.0; static const char *const use[4] = {"default", "immutable", "dynamic", "staging"};
  char own[400]; int k = 0;
  for (u32 u = 0; u < 4; u++) k += snprintf(own + k, sizeof own - k, "%s%s %.1f for %.1f (%llu)", u ? ", " : "", use[u], mem.own[u] / M, mem.used[u] / M, (unsigned long long)mem.n_own[u]);
  rt_log("d3d11: guest memory: heap blocks %.1f MiB in %llu (%.1f at most); VirtualAlloc %.1f MiB reserved in %llu regions, %.1f committed; "
         "file mappings %.1f MiB in %llu; Direct3D 11's: buffers' own MiB %s; slabs %.1f, constant buffers' initial data kept %.1f; tables %.1f; "
         "shaders' bytecode %.1f MiB in %llu; input layouts %.1f KiB; textures' memory for Map %.1f MiB (staging), %.1f (the others); "
         "on the GPU only: textures %.1f MiB in %llu",
         m.heap / M, (unsigned long long)m.heap_blocks, m.heap_most / M, m.reserved / M, (unsigned long long)m.regions, m.committed / M,
         m.mapped / M, (unsigned long long)m.mappings, own, pool.bytes / M, mem.init / M, (the_ctx ? the_ctx->n_arenas : 0) * 4.0,
         mem.shaders / M, (unsigned long long)mem.n_shaders, mem.layouts / 1024.0, mem.maps[0] / M, mem.maps[1] / M, mem.tex / M, (unsigned long long)mem.n_tex);
  rt_memory_report();
  u64 w = dvb.maps[0] + dvb.maps[1]; u32 window = frames % 1000 ? frames % 1000 : frames ? 1000 : 0;
  rt_log("d3d11: dynamic vertex and index buffers: %llu, %llu of them written more than once; written %llu times (%llu with DISCARD, %llu with NO_OVERWRITE), "
         "%.1f a frame in the last %u frames, %llu in the most", (unsigned long long)dvb.made, (unsigned long long)dvb.again, (unsigned long long)w,
         (unsigned long long)dvb.maps[0], (unsigned long long)dvb.maps[1], window ? (double)(w - dvb.window_at) / window : 0.0, window, (unsigned long long)dvb.most);
  if (frames % 1000 == 0) dvb.window_at = w;
  if (early_asks) rt_log("d3d11: queries: asked %llu times before the answer was there, slept %llu times for it", (unsigned long long)early_asks, (unsigned long long)ask_sleeps);
  u64 n = reads.age[0] + reads.age[1] + reads.age[2] + reads.age[3] + reads.age[4];
  if (n + reads.never + reads.no_wait)
    rt_log("d3d11: buffers mapped to read: %llu, of a copy of the same frame %llu, 1 frame before %llu, 2 %llu, 3 %llu, more %llu, never copied into %llu; %.2f ms from the copy to the Map, %.2f ms waited, on average; "
           "asked before the GPU was done %llu; with DO_NOT_WAIT %llu, answered WAS_STILL_DRAWING %llu, then mapped again in the same frame %llu, in a later one %llu, copied into again without being read %llu",
           (unsigned long long)(n + reads.never), (unsigned long long)reads.age[0], (unsigned long long)reads.age[1], (unsigned long long)reads.age[2], (unsigned long long)reads.age[3], (unsigned long long)reads.age[4], (unsigned long long)reads.never,
           n ? reads.since / 1000 / n : 0.0, n + reads.never ? reads.waited / 1000 / (n + reads.never) : 0.0,
           (unsigned long long)reads.due, (unsigned long long)reads.no_wait, (unsigned long long)reads.refused, (unsigned long long)reads.again, (unsigned long long)reads.later, (unsigned long long)reads.dropped);
}
// the process ends once the back end has read all the app sent, as Direct3D 9 has it: its last present was lost now and then
static void at_exit(void) { if (stats_on) stats_line(); if (exit_next) exit_next(); rt_gpu_finish(); }
static void stats_start(void) {
  const char *e = getenv("SW_D3D11_STATS"); stats_on = e && *e == '1';
  static int hooked; if (!hooked) { hooked = 1; exit_next = rt_exit_hook; rt_exit_hook = at_exit; }
}
static void stats_frame(void) {
  if (!stats_on) return;
  if (waits - waits_at > most_waits) most_waits = waits - waits_at;
  waits_at = waits;
  u64 w = dvb.maps[0] + dvb.maps[1]; if (w - dvb.at > dvb.most) dvb.most = w - dvb.at; dvb.at = w;
  if (frames % 1000 == 0) stats_line();
}

// ---- compute: dispatches wait for the compute part of the back end ----
// a compute shader's pipeline state: D3D12_COMPUTE_PIPELINE_STATE_DESC {root signature, CS {code, size}, node mask,
// cached state, flags}, its code after it
static u32 cs_pso(Shader *s) {
  if (s->pso) return s->pso;
  u32 id = new_id(), at = 16 + 56; u8 *rec = rec_begin(GPU_R_PSO, at + ((s->size + 7) & ~7u));
  u32 *h = (u32 *)rec; h[0] = id; h[1] = root_signature(1); h[2] = 1; h[3] = 0;
  memset(rec + 16, 0, 56); *(u64 *)(rec + 16 + 8) = blob_put(rec, &at, s->code, s->size); *(u64 *)(rec + 16 + 16) = s->size;
  rec_end();
  return s->pso = id;
}
static int prepare_dispatch(Ctx *x) {
  Stage *st = &x->cs;
  if (!st->shader) { static int told; if (!told++) rt_log("d3d11: a dispatch without a compute shader: skipped"); return 0; }
  arena_room(x); batch_start(x);
  if (!(x->tables_sent & 1u << 17)) { x->tables_sent |= 1u << 17; u32 *p = emit(x, GPU_L_ROOTSIG, 2); p[0] = 1; p[1] = root_signature(1); }
  if (st->dirty || !st->table || t_rows(st) > st->t_rows || cbs_moved(st, x->cs_uav, 64)) { st->table = stage_table(x, st, x->cs_uav, 64); x->tables_sent &= ~(1u << 18); }
  if (!(x->tables_sent & 1u << 18)) { x->tables_sent |= 1u << 18; u32 *p = emit(x, GPU_L_TABLE, 4); p[0] = 1; p[1] = 0; p[2] = (u32)st->table; p[3] = (u32)(st->table >> 32); }
  if (st->smp_dirty || !st->smp_table || s_rows(st) > st->s_rows) { st->smp_table = sampler_table(x, st); x->tables_sent &= ~(1u << 19); }
  if (!(x->tables_sent & 1u << 19)) { x->tables_sent |= 1u << 19; u32 *p = emit(x, GPU_L_TABLE, 4); p[0] = 1; p[1] = 1; p[2] = (u32)st->smp_table; p[3] = (u32)(st->smp_table >> 32); }
  emit(x, GPU_L_PSO, 1)[0] = cs_pso(st->shader); x->pso = 0;   // (the next draw says its own again)
  for (u32 i = 0; i < 14; i++) use_buffer(x, st->cb[i]);
  for (u32 i = 0; i < st->n_srv; i++) if (st->srv[i]) use_buffer(x, st->srv[i]->res);
  for (u32 i = 0; i < x->n_cs_uav; i++) if (x->cs_uav[i]) { use_buffer(x, x->cs_uav[i]->res); gpu_wrote(x->cs_uav[i]->res); }
  return 1;
}
IMP(d3d11, Context_Dispatch) { CTX; if (!prepare_dispatch(x)) return; u32 *p = emit(x, GPU_L_DISPATCH, 3); p[0] = (u32)ARG(1); p[1] = (u32)ARG(2); p[2] = (u32)ARG(3); }
// (buffer, offset): the group counts stay on the GPU, as an indirect draw's arguments (before, the context waited for
// the GPU and read them)
IMP(d3d11, Context_DispatchIndirect) {
  CTX; Res *r = res_of(ARG(1)); u32 off = (u32)ARG(2); u64 at;
  if (!indirect_at(r, off, 12, &at) || !prepare_dispatch(x)) return;
  at = slot_off(r) + off;
  u32 *p = emit(x, GPU_L_DISPATCH_INDIRECT, 3); p[0] = gpu_id(r); p[1] = (u32)at; p[2] = (u32)(at >> 32);
  use_buffer(x, r);
}

// ---- deferred contexts ----
// A deferred context records on any thread: each method that draws, copies or sets state is written down with its
// arguments and copies of the memory they point at (defer), holding each object it names; a setter also changes the
// context's own state, which its Get methods answer. Map with DISCARD gives memory of the list's own, NO_OVERWRITE
// after it in the same list the same memory; what is in it when the list is executed is written, as a Map with
// DISCARD of the immediate context would. FinishCommandList hands the calls over in a command list; ExecuteCommandList
// makes them on the immediate context, as Direct3D 11's runtime does when the driver makes no command lists (what
// CheckFeatureSupport says): the state cleared before and after, or kept when asked.
u64 rt_method_import(const char *dll, const char *name);   // process.c: an IMP by name, 0 when the runtime has none
void rt_import_set_pop(u64 addr, int bytes);               // process.c: the bytes a 32-bit guest's call of it removes
static Call *rec_call(Rec *r, u32 kind) {
  if (r->n == r->cap) { r->cap = r->cap ? 2 * r->cap : 256; r->calls = realloc(r->calls, sizeof(Call) * r->cap); }
  Call *e = &r->calls[r->n++]; memset(e, 0, sizeof *e); e->kind = kind; return e;
}
static void rec_hold(Rec *r, D11 *o) {
  if (!o) return;
  if (r->n_objs == r->cap_objs) { r->cap_objs = r->cap_objs ? 2 * r->cap_objs : 256; r->objs = realloc(r->objs, sizeof(D11 *) * r->cap_objs); }
  ref(o); r->objs[r->n_objs++] = o;
}
// n bytes of the list's own (16-byte aligned), a copy of src unless it is null (then zeros)
static void *rec_copy(Rec *r, const void *src, size_t n) {
  size_t m = (n + 15) & ~(size_t)15; u8 *p;
  if (r->n_chunks == r->cap_chunks) { r->cap_chunks = r->cap_chunks ? 2 * r->cap_chunks : 16; r->chunks = realloc(r->chunks, sizeof(u8 *) * r->cap_chunks); }
  if (m > 16384) { p = aligned_alloc(16, m); r->chunks[r->n_chunks++] = p; }
  else {
    if (m > r->left) { r->at = aligned_alloc(16, 65536); r->left = 65536; r->chunks[r->n_chunks++] = r->at; }
    p = r->at; r->at += m; r->left -= (u32)m;
  }
  if (src) memcpy(p, src, n); else memset(p, 0, n);
  return p;
}
static void rec_free(Rec *r) {
  for (u32 i = 0; i < r->n; i++) if (r->calls[i].kind == CALL_STATE) { Ctx *s = (Ctx *)(uptr)r->calls[i].a[0]; clear_state(s); free(s); }
  for (u32 i = 0; i < r->n_objs; i++) unref(r->objs[i]);
  for (u32 i = 0; i < r->n_chunks; i++) bury(r->chunks[i]);   // (two presents later)
  free(r->calls); free(r->objs); free(r->chunks); memset(r, 0, sizeof *r);
}
static void let_go(D11 *o) {
  if (o->kind == K_CMDLIST) { rec_free(&((CmdList *)o)->rec); return; }
  Ctx *x = (Ctx *)o; clear_state(x); rec_free(&x->rec); free(x->maps);
}
// d's bound state made s's (each object with a reference), all of it to be said again
static void copy_state(Ctx *d, Ctx *s) {
  for (int k = 0; k <= STAGES; k++) {
    Stage *a = k < STAGES ? &d->st[k] : &d->cs, *b = k < STAGES ? &s->st[k] : &s->cs;
    hold(&a->shader, b->shader);
    for (int i = 0; i < 14; i++) { hold(&a->cb[i], b->cb[i]); a->cb_first[i] = b->cb_first[i]; a->cb_count[i] = b->cb_count[i]; }
    for (int i = 0; i < 128; i++) hold(&a->srv[i], b->srv[i]);
    for (int i = 0; i < 16; i++) hold(&a->smp[i], b->smp[i]);
    for (int i = 0; i < 8; i++) hold(&a->uav[i], b->uav[i]);
    a->n_srv = b->n_srv; a->n_smp = b->n_smp; a->dirty = a->smp_dirty = 1;
  }
  for (int i = 0; i < 64; i++) hold(&d->cs_uav[i], s->cs_uav[i]);
  d->n_cs_uav = s->n_cs_uav;
  for (int i = 0; i < 32; i++) { hold(&d->vb[i].buf, s->vb[i].buf); d->vb[i].stride = s->vb[i].stride; d->vb[i].offset = s->vb[i].offset; }
  d->n_vb = s->n_vb; hold(&d->ib, s->ib); d->ib_format = s->ib_format; d->ib_offset = s->ib_offset; hold(&d->il, s->il); d->topology = s->topology;
  hold(&d->blend, s->blend); hold(&d->rast, s->rast); hold(&d->depth, s->depth);
  memcpy(d->blend_factor, s->blend_factor, 16); d->sample_mask = s->sample_mask; d->stencil_ref = s->stencil_ref;
  for (int i = 0; i < 8; i++) hold(&d->rtv[i], s->rtv[i]);
  hold(&d->dsv, s->dsv); d->n_rtv = s->n_rtv;
  memcpy(d->vp, s->vp, sizeof d->vp); d->n_vp = s->n_vp; memcpy(d->sc, s->sc, sizeof d->sc); d->n_sc = s->n_sc;
  d->vb_dirty = d->ib_dirty = d->vp_dirty = d->rt_dirty = d->om_dirty = 1;
}
// the vtable of deferred contexts: "Deferred_<method>" where there is one, else the immediate context's
static gptr deferred_vtable(void) {
  static gptr vt;
  pthread_mutex_lock(&d11_lock);
  if (!vt) {
    const ComLayout *l = &d3d11_layouts[K_CONTEXT]; u64 base = vtable(K_CONTEXT); void *t = calloc(l->count, PTR_SIZE);
    for (unsigned i = 0; i < l->count; i++) {
      char n[96]; snprintf(n, sizeof n, "Deferred_%s", l->methods[i]);
      u64 a = rt_method_import("d3d11", n);
      if (a) { if (PTR_SIZE == 4) rt_import_set_pop(a, l->bytes[i]); }
      else a = MP(base + PTR_SIZE * i);
      MP((uptr)t + PTR_SIZE * i) = a;
    }
    vt = (gptr)(uptr)t;
  }
  pthread_mutex_unlock(&d11_lock);
  return vt;
}
static Ctx *make_deferred(u32 flags) {
  Ctx *x = obj_new(K_CONTEXT, sizeof(Ctx));
  x->o.vtbl = deferred_vtable(); x->deferred = 1; x->flags = flags; x->sample_mask = 0xFFFFFFFFu;
  for (int i = 0; i < 4; i++) x->blend_factor[i] = 1;
  static int told; if (!told++) rt_log("d3d11: CreateDeferredContext: a deferred context (its command lists are made on the immediate context)");
  return x;
}
// UpdateSubresource's (resource, subresource, box, data, row pitch, depth pitch): a copy of the bytes it reads. With a
// box, from data moved by the box's place, as Direct3D 11's runtime reads it when the driver makes no command lists
// (UpdateSubresource's documented workaround moves data back by as much)
static u64 update_source(Cpu *c, Rec *rc) {
  Res *r = res_of(ARG(1)); u64 box = ARG(3), src = ARG(4); u32 rp = (u32)ARG(5), dp = (u32)ARG(6), b[6] = {0, 0, 0, 0, 0, 0};
  if (!r || !src) return 0;
  if (box) memcpy(b, (void *)GP(box), 24);
  if (r->dim == 0) { u32 lo = box ? b[0] : 0, hi = box ? b[3] : r->bytes; if (hi > r->bytes) hi = r->bytes; return lo < hi ? (uptr)rec_copy(rc, (void *)GP(src + lo), hi - lo) : 0; }
  u32 sub = (u32)ARG(2); if (sub >= subs_of(r)) return 0;
  u32 block, bpe = fmt_bytes(r->format, &block), mip = sub % r->mips;
  u32 w = box ? b[3] - b[0] : mip_size(r->width, mip), h = box ? b[4] - b[1] : mip_size(r->height, mip), d = box ? b[5] - b[2] : r->dim == 3 ? mip_size(r->depth, mip) : 1;
  if (!w || !h || !d || w > 16384 || h > 16384 || d > 2048) return 0;
  u64 off = box ? (u64)b[2] * dp + (u64)(b[1] / block) * rp + (u64)(b[0] / block) * bpe : 0;
  size_t n = (size_t)(d - 1) * dp + (size_t)((h + block - 1) / block - 1) * rp + (w + block - 1) / block * bpe;
  return (uptr)rec_copy(rc, (void *)GP(src + off), n);
}
// A call of a deferred context written down. spec, a letter for each argument after `this`: i a value; o an object;
// f a float; x a pointer not read (passed as null); 4 16 bytes (a colour); B a box (24); D UpdateSubresource's data;
// O, U, V, R an array of objects, of 32-bit values, of viewports (24 bytes), of rectangles (16), as many as the
// argument whose number follows says. state: a setter, which changes the context's own state too.
static void defer(Cpu *c, ImportFn fn, const char *spec, int state) {
  Ctx *x = (Ctx *)obj(ARG(0)); if (!x || !x->deferred) return;
  Rec *rc = &x->rec; u64 a[10] = {0}; int k = 1;
  for (const char *p = spec; *p; p++, k++) {
    u64 v = ARG(k); char t = *p;
    if (t == 'o') rec_hold(rc, obj(v));
    else if (t == 'x') v = 0;
    else if (t == 'f') { if (PTR_SIZE == 8) { float f = X[k].ps[0]; u32 bits; memcpy(&bits, &f, 4); v = bits; } }
    else if (t == '4') { if (v) v = (uptr)rec_copy(rc, (void *)GP(v), 16); }
    else if (t == 'B') { if (v) v = (uptr)rec_copy(rc, (void *)GP(v), 24); }
    else if (t == 'D') v = update_source(c, rc);
    else if (t == 'O' || t == 'U' || t == 'V' || t == 'R') {
      int at = *++p - '0'; u32 n = (u32)ARG(at), each = t == 'O' ? PTR_SIZE : t == 'U' ? 4 : t == 'V' ? 24 : 16;   // (ARG reads its argument more than once)
      if (v && n && n != 0xFFFFFFFFu) {   // (D3D11_KEEP_*: the array is not read)
        if (n > 128) { static int told; if (!told++) rt_log("d3d11: a deferred context's call with %u elements: not recorded", n); return; }
        v = (uptr)rec_copy(rc, (void *)GP(v), (size_t)each * n);
        if (t == 'O') for (u32 i = 0; i < n; i++) rec_hold(rc, obj(MP(v + PTR_SIZE * i)));
      }
    }
    a[k - 1] = v;
  }
  Call *e = rec_call(rc, CALL_RUN); e->fn = fn; e->spec = spec; memcpy(e->a, a, sizeof a);
  if (state) fn(c);
  RET(0);
}
// fn called as the guest would, on x with arguments a: in registers and in frame, a stack of the caller's
static void invoke(Cpu *c, Ctx *x, ImportFn fn, const char *spec, const u64 *a, u64 *frame) {
  int k = 1;
#if PTR_SIZE == 8
  R[RCX] = (uptr)x;
  for (const char *p = spec; *p; p++, k++) {
    if (*p == 'O' || *p == 'U' || *p == 'V' || *p == 'R') p++;
    u64 v = a[k - 1];
    if (k == 1) R[RDX] = v; else if (k == 2) R[8] = v; else if (k == 3) R[9] = v; else frame[1 + k] = v;
    if (*p == 'f' && k < 4) { u32 bits = (u32)v; float f; memcpy(&f, &bits, 4); X[k].ps[0] = f; }
  }
#else
  u32 *s = (u32 *)frame; s[1] = (u32)(uptr)x;
  for (const char *p = spec; *p; p++, k++) { if (*p == 'O' || *p == 'U' || *p == 'V' || *p == 'R') p++; s[1 + k] = (u32)a[k - 1]; }
#endif
  R[RSP] = (uptr)frame;
  fn(c);
}
// a list's calls made on x (the immediate context), the caller's registers kept
static void run_rec(Cpu *c, Ctx *x, Rec *rc) {
  u64 regs[16]; V xmm[4]; memcpy(regs, R, sizeof regs); memcpy(xmm, X, sizeof xmm);
  u64 frame[16] __attribute__((aligned(16)));
  for (u32 i = 0; i < rc->n; i++) {
    Call *e = &rc->calls[i];
    if (e->kind == CALL_STATE) copy_state(x, (Ctx *)(uptr)e->a[0]);
    else if (e->kind == CALL_RUN) invoke(c, x, e->fn, e->spec, e->a, frame);
    else {   // Map with DISCARD, the bytes, Unmap
      u64 mapped[2] = {0, 0}, m[5] = {e->a[0], e->a[1], 4, 0, (uptr)mapped}, u[2] = {e->a[0], e->a[1]};
      invoke(c, x, imp_d3d11_Context_Map, "oiiii", m, frame);
      u64 p = MP((uptr)mapped); if (p) memcpy((void *)GP(p), (void *)(uptr)e->a[2], (size_t)e->a[3]);
      invoke(c, x, imp_d3d11_Context_Unmap, "oi", u, frame);
    }
  }
  memcpy(R, regs, sizeof regs); memcpy(X, xmm, sizeof xmm);
}
// (command list, restore the context's state)
IMP(d3d11, Context_ExecuteCommandList) {
  CTX; CmdList *l = (CmdList *)obj(ARG(1)); int keep = (u32)ARG(2) != 0;
  if (!l || l->o.kind != K_CMDLIST) return;
  Ctx *saved = 0; if (keep) { saved = calloc(1, sizeof(Ctx)); copy_state(saved, x); }
  clear_state(x);
  run_rec(c, x, &l->rec);
  if (saved) { copy_state(x, saved); clear_state(saved); free(saved); } else clear_state(x);
}
// (restore the context's state, &list): the calls so far become a list; the next one begins with the context's state
// (kept), or with none (cleared)
IMP(d3d11, Deferred_FinishCommandList) {
  Ctx *x = (Ctx *)obj(ARG(0)); u64 pp = ARG(2);
  if (!x || !pp) { RET(E_INVALIDARG); return; }
  CmdList *l = obj_new(K_CMDLIST, sizeof(CmdList)); l->flags = x->flags; l->rec = x->rec; memset(&x->rec, 0, sizeof x->rec); x->n_maps = 0;
  if ((u32)ARG(1)) { Ctx *s = calloc(1, sizeof(Ctx)); copy_state(s, x); rec_call(&x->rec, CALL_STATE)->a[0] = (uptr)s; }
  else clear_state(x);
  MP(pp) = (uptr)l; RET(S_OK);
}
IMP(d3d11, Deferred_ExecuteCommandList) {   // a list in a list: the context's state after it as on the immediate one
  defer(c, imp_d3d11_Context_ExecuteCommandList, "oi", 0);
  Ctx *x = (Ctx *)obj(ARG(0)); if (x && !(u32)ARG(2)) clear_state(x);
}
// (resource, subresource, type, flags, &mapped): WRITE_DISCARD (4), memory of the list's own for the subresource; or
// WRITE_NO_OVERWRITE (5) after one in the same list, the same memory. Nothing else maps on a deferred context.
IMP(d3d11, Deferred_Map) {
  Ctx *x = (Ctx *)obj(ARG(0)); Res *r = res_of(ARG(1)); u32 sub = (u32)ARG(2), type = (u32)ARG(3); u64 out = ARG(5);
  if (out) { MP(out) = 0; M32(out + PTR_SIZE) = M32(out + PTR_SIZE + 4) = 0; }
  if (!x || !r || (type != 4 && type != 5) || (r->dim && sub >= subs_of(r))) { RET(E_INVALIDARG); return; }
  u32 pitch = r->bytes, slice = r->bytes; size_t n = r->bytes;
  if (r->dim) {
    u32 block, bpe = fmt_bytes(r->format, &block), mip = sub % r->mips, w = mip_size(r->width, mip), h = mip_size(r->height, mip), d = r->dim == 3 ? mip_size(r->depth, mip) : 1;
    pitch = ((w + block - 1) / block * bpe + 15) & ~15u; slice = pitch * ((h + block - 1) / block); n = (size_t)slice * d;   // (sub_of's)
  }
  u32 i = 0; while (i < x->n_maps && !(x->maps[i].r == r && x->maps[i].sub == sub)) i++;
  void *p;
  if (type == 5) {
    if (i == x->n_maps) { static int told; if (!told++) rt_log("d3d11: Map with NO_OVERWRITE on a deferred context before one with DISCARD in the list: E_INVALIDARG"); RET(E_INVALIDARG); return; }
    p = x->maps[i].p;
  } else {
    p = rec_copy(&x->rec, 0, n); rec_hold(&x->rec, &r->o);
    Call *e = rec_call(&x->rec, CALL_WRITE); e->a[0] = (uptr)r; e->a[1] = sub; e->a[2] = (uptr)p; e->a[3] = n;
    if (i == x->n_maps) {
      if (x->n_maps == x->cap_maps) { x->cap_maps = x->cap_maps ? 2 * x->cap_maps : 16; x->maps = realloc(x->maps, sizeof *x->maps * x->cap_maps); }
      x->n_maps++;
    }
    x->maps[i].r = r; x->maps[i].sub = sub; x->maps[i].p = p;
  }
  if (out) { MP(out) = (uptr)p; M32(out + PTR_SIZE) = pitch; M32(out + PTR_SIZE + 4) = slice; }
  RET(S_OK);
}
IMP(d3d11, Deferred_Unmap) {}   // (what the memory holds is read when the list is executed)
IMP(d3d11, Deferred_GetData) { RET(0x887A0001u); }   // DXGI_ERROR_INVALID_CALL: not a deferred context's
IMP(d3d11, Deferred_Flush) {}
IMP(d3d11, Deferred_Flush1) {}
IMP(d3d11, Deferred_QueryInterface) {   // itself as a context; anything else as the immediate context answers
  if (ARG(2) && has_iid(K_CONTEXT, ARG(1))) { ref(obj(ARG(0))); MP(ARG(2)) = ARG(0); RET(S_OK); return; }
  imp_d3d11_Context_QueryInterface(c);
}
IMP(d3d11, Deferred_AddRef) { D11 *o = obj(ARG(0)); if (o) ref(o); RET(o ? o->refs : 0); }
IMP(d3d11, Deferred_Release) { RET(unref(obj(ARG(0)))); }
IMP(d3d11, Deferred_GetType) { RET(1); }   // D3D11_DEVICE_CONTEXT_DEFERRED
IMP(d3d11, Deferred_GetContextFlags) { Ctx *x = (Ctx *)obj(ARG(0)); RET(x ? x->flags : 0); }
// the setters: written down, and the context's own state
IMP(d3d11, Deferred_VSSetConstantBuffers) { defer(c, imp_d3d11_Context_VSSetConstantBuffers, "iiO2", 1); }
IMP(d3d11, Deferred_PSSetConstantBuffers) { defer(c, imp_d3d11_Context_PSSetConstantBuffers, "iiO2", 1); }
IMP(d3d11, Deferred_GSSetConstantBuffers) { defer(c, imp_d3d11_Context_GSSetConstantBuffers, "iiO2", 1); }
IMP(d3d11, Deferred_CSSetConstantBuffers) { defer(c, imp_d3d11_Context_CSSetConstantBuffers, "iiO2", 1); }
IMP(d3d11, Deferred_VSSetConstantBuffers1) { defer(c, imp_d3d11_Context_VSSetConstantBuffers1, "iiO2U2U2", 1); }
IMP(d3d11, Deferred_PSSetConstantBuffers1) { defer(c, imp_d3d11_Context_PSSetConstantBuffers1, "iiO2U2U2", 1); }
IMP(d3d11, Deferred_GSSetConstantBuffers1) { defer(c, imp_d3d11_Context_GSSetConstantBuffers1, "iiO2U2U2", 1); }
IMP(d3d11, Deferred_CSSetConstantBuffers1) { defer(c, imp_d3d11_Context_CSSetConstantBuffers1, "iiO2U2U2", 1); }
IMP(d3d11, Deferred_VSSetShaderResources) { defer(c, imp_d3d11_Context_VSSetShaderResources, "iiO2", 1); }
IMP(d3d11, Deferred_PSSetShaderResources) { defer(c, imp_d3d11_Context_PSSetShaderResources, "iiO2", 1); }
IMP(d3d11, Deferred_GSSetShaderResources) { defer(c, imp_d3d11_Context_GSSetShaderResources, "iiO2", 1); }
IMP(d3d11, Deferred_CSSetShaderResources) { defer(c, imp_d3d11_Context_CSSetShaderResources, "iiO2", 1); }
IMP(d3d11, Deferred_VSSetSamplers) { defer(c, imp_d3d11_Context_VSSetSamplers, "iiO2", 1); }
IMP(d3d11, Deferred_PSSetSamplers) { defer(c, imp_d3d11_Context_PSSetSamplers, "iiO2", 1); }
IMP(d3d11, Deferred_GSSetSamplers) { defer(c, imp_d3d11_Context_GSSetSamplers, "iiO2", 1); }
IMP(d3d11, Deferred_CSSetSamplers) { defer(c, imp_d3d11_Context_CSSetSamplers, "iiO2", 1); }
IMP(d3d11, Deferred_VSSetShader) { defer(c, imp_d3d11_Context_VSSetShader, "oxi", 1); }
IMP(d3d11, Deferred_PSSetShader) { defer(c, imp_d3d11_Context_PSSetShader, "oxi", 1); }
IMP(d3d11, Deferred_CSSetShader) { defer(c, imp_d3d11_Context_CSSetShader, "oxi", 1); }
IMP(d3d11, Deferred_GSSetShader) { defer(c, imp_d3d11_Context_GSSetShader, "oxi", 1); }
IMP(d3d11, Deferred_CSSetUnorderedAccessViews) { defer(c, imp_d3d11_Context_CSSetUnorderedAccessViews, "iiO2U2", 1); }
IMP(d3d11, Deferred_IASetInputLayout) { defer(c, imp_d3d11_Context_IASetInputLayout, "o", 1); }
IMP(d3d11, Deferred_IASetPrimitiveTopology) { defer(c, imp_d3d11_Context_IASetPrimitiveTopology, "i", 1); }
IMP(d3d11, Deferred_IASetVertexBuffers) { defer(c, imp_d3d11_Context_IASetVertexBuffers, "iiO2U2U2", 1); }
IMP(d3d11, Deferred_IASetIndexBuffer) { defer(c, imp_d3d11_Context_IASetIndexBuffer, "oii", 1); }
IMP(d3d11, Deferred_OMSetBlendState) { defer(c, imp_d3d11_Context_OMSetBlendState, "o4i", 1); }
IMP(d3d11, Deferred_OMSetDepthStencilState) { defer(c, imp_d3d11_Context_OMSetDepthStencilState, "oi", 1); }
IMP(d3d11, Deferred_RSSetState) { defer(c, imp_d3d11_Context_RSSetState, "o", 1); }
IMP(d3d11, Deferred_RSSetViewports) { defer(c, imp_d3d11_Context_RSSetViewports, "iV1", 1); }
IMP(d3d11, Deferred_RSSetScissorRects) { defer(c, imp_d3d11_Context_RSSetScissorRects, "iR1", 1); }
IMP(d3d11, Deferred_OMSetRenderTargets) { defer(c, imp_d3d11_Context_OMSetRenderTargets, "iO1o", 1); }
IMP(d3d11, Deferred_OMSetRenderTargetsAndUnorderedAccessViews) { defer(c, imp_d3d11_Context_OMSetRenderTargetsAndUnorderedAccessViews, "iO1oiiO5U5", 1); }
IMP(d3d11, Deferred_ClearState) { defer(c, imp_d3d11_Context_ClearState, "", 1); }
// the work: written down
IMP(d3d11, Deferred_Draw) { defer(c, imp_d3d11_Context_Draw, "ii", 0); }
IMP(d3d11, Deferred_DrawIndexed) { defer(c, imp_d3d11_Context_DrawIndexed, "iii", 0); }
IMP(d3d11, Deferred_DrawInstanced) { defer(c, imp_d3d11_Context_DrawInstanced, "iiii", 0); }
IMP(d3d11, Deferred_DrawIndexedInstanced) { defer(c, imp_d3d11_Context_DrawIndexedInstanced, "iiiii", 0); }
IMP(d3d11, Deferred_DrawInstancedIndirect) { defer(c, imp_d3d11_Context_DrawInstancedIndirect, "oi", 0); }
IMP(d3d11, Deferred_DrawIndexedInstancedIndirect) { defer(c, imp_d3d11_Context_DrawIndexedInstancedIndirect, "oi", 0); }
IMP(d3d11, Deferred_Dispatch) { defer(c, imp_d3d11_Context_Dispatch, "iii", 0); }
IMP(d3d11, Deferred_DispatchIndirect) { defer(c, imp_d3d11_Context_DispatchIndirect, "oi", 0); }
IMP(d3d11, Deferred_Begin) { defer(c, imp_d3d11_Context_Begin, "o", 0); }
IMP(d3d11, Deferred_End) { defer(c, imp_d3d11_Context_End, "o", 0); }
IMP(d3d11, Deferred_CopyResource) { defer(c, imp_d3d11_Context_CopyResource, "oo", 0); }
IMP(d3d11, Deferred_CopySubresourceRegion) { defer(c, imp_d3d11_Context_CopySubresourceRegion, "oiiiioiB", 0); }
IMP(d3d11, Deferred_CopySubresourceRegion1) { defer(c, imp_d3d11_Context_CopySubresourceRegion1, "oiiiioiBi", 0); }
IMP(d3d11, Deferred_UpdateSubresource) { defer(c, imp_d3d11_Context_UpdateSubresource, "oiBDii", 0); }
IMP(d3d11, Deferred_UpdateSubresource1) { defer(c, imp_d3d11_Context_UpdateSubresource1, "oiBDiii", 0); }
IMP(d3d11, Deferred_ClearRenderTargetView) { defer(c, imp_d3d11_Context_ClearRenderTargetView, "o4", 0); }
IMP(d3d11, Deferred_ClearDepthStencilView) { defer(c, imp_d3d11_Context_ClearDepthStencilView, "oifi", 0); }
IMP(d3d11, Deferred_ClearUnorderedAccessViewUint) { defer(c, imp_d3d11_Context_ClearUnorderedAccessViewUint, "o4", 0); }
IMP(d3d11, Deferred_ClearUnorderedAccessViewFloat) { defer(c, imp_d3d11_Context_ClearUnorderedAccessViewFloat, "o4", 0); }
IMP(d3d11, Deferred_ClearView) { defer(c, imp_d3d11_Context_ClearView, "o4R4i", 0); }
IMP(d3d11, Deferred_GenerateMips) { defer(c, imp_d3d11_Context_GenerateMips, "o", 0); }
IMP(d3d11, Deferred_ResolveSubresource) { defer(c, imp_d3d11_Context_ResolveSubresource, "oioii", 0); }
