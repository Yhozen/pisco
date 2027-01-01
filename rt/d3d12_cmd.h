// SPDX-License-Identifier: GPL-2.0-or-later
// The stream between the graphics front ends (on the app's threads: rt/gdk/d3d12.c for Direct3D 12 and the
// console's D3D12.X; rt/windows-x86/d3d9_gpu.c for Direct3D 9, with the explicit records further down) and the GPU back
// end (web/gpu/backend.js on the page, web/gpu/null.js in Node). tools/gen-cmd-js.mjs turns every
// `#define GPU_<NAME> <value>` line of this file into web/gpu/cmd.gen.js: keep one define per line.
//
// The ring lives in shared memory: a header, then GPU_RING_BYTES of records. A record is
// [u32 op][u32 bytes, header included, a multiple of 4][payload]. The front end appends at `head`,
// the back end consumes at `tail` (both byte counters that only grow; position = counter % size).
// A record never wraps: GPU_R_WRAP sends the reader back to the start. Positions are multiples of 4, so a
// GPU_R_WRAP may start in the ring's last 4 bytes: its second word is then just past the ring, and the ring's
// memory has GPU_RING_TAIL bytes there for it (the reader reads it there too).
//
// Guest addresses are 64 bits where they cross (lo, hi words). A back end reads one as the runtime's GP() does: in a
// 32-bit memory (wasm32) its low 32 bits name the byte (the console's tags above them are dropped), in a 64-bit one
// (wasm64, docs/memory.md) all of it. The ring itself and its records may sit anywhere in either.
#pragma once

#define GPU_RING_BYTES 16777216
#define GPU_RING_TAIL 64
// header words (u32 index)
#define GPU_H_HEAD 0
#define GPU_H_TAIL 1
#define GPU_H_SIZE 2
#define GPU_H_EPOCH 3
#define GPU_H_SUBMITTED 4
#define GPU_H_CONSUMED 5
#define GPU_H_PRESENTS 6
#define GPU_H_INFLIGHT 7
// How far guest memory is written. The tail says which records were read (their room in the ring is free again); what
// a GPU_EXECUTE_LATE list reads back may come after that. SETTLES: 1, set by a back end before it reads the first record:
// it keeps SETTLED, a position like the tail, up to which everything the records ask of guest memory is there. It is
// never past the record at the tail, and inside that record only in a GPU_EXECUTE_LATE list that the back end sends to
// the GPU in parts: at the first word of one of the list's commands, once all that the commands before it ask is
// there. So what a list asks early is there before its last part has run. It is at the record's end only when the tail
// is, and it stays at such a place after the tail has left the record, until what the part from there asked is written:
// behind the tail it need not be a record's beginning (compare it with a place; do not step records from it). It stays
// at most GPU_RING_BYTES behind the tail, and at most GPU_ANSWERS_DUE segments of lists are owed at a time (the native host: 96, and a page after a frame of more than 16): the back end waits before it reads on. A back
// end without it (SETTLES 0) has written it all when the tail moves.
#define GPU_H_SETTLES 8
#define GPU_H_SETTLED 9
#define GPU_ANSWERS_DUE 16
// What the back end's device can do, set before it reads the first record (so it is there once any record was read:
// rt_gpu_drain); 0 from a back end that does not say
#define GPU_H_FEATURES 10
// textures of the block-compressed formats, BC1 to BC7 (WebGPU's texture-compression-bc)
#define GPU_FEATURE_BC 1
// GPU_L_TIMESTAMP writes the GPU's own time (WebGPU's timestamp-query)
#define GPU_FEATURE_TIMESTAMP 2
// ray queries in shaders, GPU_L_RAYS_BUILD, and storage buffers a shader has by their addresses (no browser has the first:
// the native host does, docs/native-host.md)
#define GPU_FEATURE_RAYS 4
// storage textures of 23 more formats, R8_UNORM and R10G10B10A2_UNORM among them (WebGPU's texture-formats-tier1)
#define GPU_FEATURE_FORMATS 8
// 16-bit numbers in shaders and in the buffers they read, floats and integers (WebGPU's shader-f16 has the floats only: the
// native host has both)
#define GPU_FEATURE_16BIT 16
// 64-bit integers in shaders, and atomic operations on them in buffers and in textures. A page whose device has WebGPU's
// atomic-vec2u-min-max says so too: it has the largest and the smallest, that give nothing back (docs/spec/shaders.md)
#define GPU_FEATURE_INT64 32
// operations across a wave of a shader's threads (WebGPU's subgroups). How many threads a wave has at least and at most, as
// powers of 2: the features' bits 16 to 19 and 20 to 23
#define GPU_FEATURE_WAVES 64
#define GPU_FEATURE_WAVE_LEAST_SHIFT 16
#define GPU_FEATURE_WAVE_MOST_SHIFT 20
// how many times the display has shown a frame, at most about 60 a second (web/gpu/refresh.js), 0 where the host does not
// say: a present that waits for the display waits for this word to grow (rt_gpu_refresh)
#define GPU_H_REFRESHES 11
// 1 once the back end's device is lost (0 from a back end that does not say). It is set before the tail or SETTLED moves
// past a record whose bytes did not come back for that reason, so a program that waited for them can be told
#define GPU_H_LOST 12
#define GPU_H_WORDS 16

// The ids in the records (resources, root signatures, pipeline states) are the front end's that makes them, each front
// end's in a range of its own, so that a back end can tell whose a record is (web/gpu/backend.js gives a Direct3D 11
// pipeline state a layout of its own, web/gpu/sent.js tells a Vulkan buffer): Direct3D 12's and 9's from 1, Direct3D
// 11's from GPU_ID_D3D11 up to GPU_ID_VULKAN, Vulkan's from there. A part of the contract (docs/spec/host.md): a
// front end's ids stay inside its range. Nothing stops a counter at its range's end: each is used for one object and
// never again, and a program would have to make a billion objects (536 million with Direct3D 11) to reach it.
#define GPU_ID_D3D11 0x40000000u
#define GPU_ID_VULKAN 0x60000000u

// ---- ring records ----
#define GPU_R_WRAP 0
// id, dimension (0 buffer, 2 tex2d, 3 tex3d, 1 tex1d), format, width lo, width hi, height, depth or array size,
// mip levels, sample count, flags, heap type, guest backing lo (0: none), gpu va lo, gpu va hi[, guest backing hi:
// a record of 14 words has 0 there (front ends whose resources never have backing, or are wasm32 only)].
// A buffer with backing: guest memory holds its bytes (the GPU's copy is uploaded before work reads it and
// read back after work writes it). A texture with backing: its texels sit in guest memory in the app
// layout (subresources one after another, as GetCopyableFootprints places them) and the GPU follows them.
#define GPU_R_RESOURCE 1
// in its flags, beside D3D12's: a D3D12 buffer, which gets 64 KiB past its end on the GPU (a constant buffer view
// near the end still has the 64 KiB its translated shader declares; WebGPU checks the bound range against it)
#define GPU_RESOURCE_CBV_TAIL 0x80000000u
// a buffer with backing that the CPU only writes (Direct3D 11's without D3D11_CPU_ACCESS_READ: the app cannot map it
// to read): what the GPU writes to it is not read back into its backing. The back end holds those bytes: it does not
// take them from the backing again until the app writes them (GPU_L_BUFFER_HOME, or a GPU_L_MEM_ operation there)
#define GPU_RESOURCE_WRITE_ONLY 0x40000000u
// a 2D render target or depth buffer (one level, one layer) the back end may make larger than it is told: the host's
// render scale (docs/rendering.md) draws it with that many texels a pixel each way. Every record still names its
// pixels in the size the resource was created with (a pass's viewport and scissor, a write's rectangle, a read-back's
// rows), and a draw reads it only through normalized coordinates. Direct3D 9's and OpenGL's targets have it; a front
// end whose shaders read a target by its pixels (Direct3D 11 and 12, Vulkan) does not set it
#define GPU_RESOURCE_SCALABLE 0x20000000u
// a buffer with backing whose every write in guest memory the front end reports, before work that reads the bytes:
// a write by the CPU with GPU_L_BUFFER_HOME (its bytes), a write by the GPU's work by that work. What the back end has
// sent of it is then current until a report, and is not sent again. Direct3D 11's buffers but staging ones (whose
// writes Map and Unmap, UpdateSubresource and the copies report: rt/windows/d3d11.c). Without it a buffer's bytes are
// sent in each submission that reads them (Direct3D 12's, which an app maps and writes with no call)
#define GPU_RESOURCE_REPORTED 0x10000000u
// a buffer with backing whose bytes the front end reads or writes in guest memory only once GPU_H_SETTLED is past the
// work that used it last: what a GPU_EXECUTE_LATE list writes to it may come home after the tail has moved, as a
// query's count does. Direct3D 11's staging buffers that the CPU reads. What a list without GPU_EXECUTE_LATE writes to
// it may come home after the tail has moved too, but before any fence is written that a GPU_R_SIGNAL after the list
// names: Direct3D 12's buffers of a read back heap, which an app reads once a fence says so
#define GPU_RESOURCE_READ_LATE 0x08000000u
// a buffer in a PC app's Direct3D 12 upload heap: only the CPU writes it, with no call, and what a list reads of it is
// written before that list's record is published, or before the CPU signals a fence that a GPU_R_WAIT ahead of the list
// waits for (Direct3D 12's rule: bytes a list may still read are not written). So the back end may keep a copy, send the
// pages that differ, and not look again at what it saw after a later list's record was there (web/gpu/sent.js)
#define GPU_RESOURCE_UPLOAD 0x04000000u
// id
#define GPU_R_DESTROY 2
// id, bytes, the serialized root signature (RTS0 part or a whole container holding one)
#define GPU_R_ROOTSIG 3
// id, root signature id, 0 graphics / 1 compute, desc bytes, element count, then the desc
// (D3D12_GRAPHICS_PIPELINE_STATE_DESC, 656 bytes) with every pointer replaced by an offset into
// this record, input elements (32 bytes each, name at an offset), names, shader blobs
#define GPU_R_PSO 4
// A shader blob of a pipeline state may be a SPIR-V module (Vulkan's: its first word is 0x07230203, as given to
// vkCreateShaderModule). Its translation is named by the first 16 bytes of the SHA-256 of the module's bytes, in hex
// (web/gpu/spirv.js), and the record has a trailer, which the desc's CachedPSO field names: the trailer's offset into
// the record (u64) and its bytes (u64), at desc + GPU_PSO_TRAILER_GRAPHICS or desc + GPU_PSO_TRAILER_COMPUTE. The
// trailer: GPU_PSO_SPIRV_MAGIC, stage count, then GPU_PSO_STAGE_WORDS words for each stage:
//   the desc's shader field it is for (0 VS or CS, 1 PS, 2 DS, 3 HS, 4 GS: their order in the desc),
//   its entry point's name: an offset into the record (NUL-terminated UTF-8; 0: the translation's first entry point
//   of that stage),
//   its specialization constants: a count, and the offset into the record of that many (constant id, value) word
//   pairs. A value is the constant's bits: a 32-bit one whole, a boolean 0 or 1, a 16-bit one in the low half (WGSL
//   has no 64-bit override). The back end gives each to the override @id(<constant id>) the translation kept; one
//   the translation froze to its default (an OpSpecConstantOp's operand, a workgroup size) is said once when it differs.
// Offsets are 4-byte aligned. A SPIR-V module's bindings: docs/spec/recipe.md#shaders (set s, binding b at space s,
// register b; push constants are root constants at space GPU_PUSH_SPACE, register 0, which the translation reads at
// @group(0) @binding(GPU_PUSH_BINDING)).
#define GPU_PSO_TRAILER_GRAPHICS 632
#define GPU_PSO_TRAILER_COMPUTE 32
#define GPU_PSO_SPIRV_MAGIC 1414942803
#define GPU_PSO_STAGE_WORDS 4
#define GPU_PUSH_SPACE 9
#define GPU_PUSH_BINDING 900
// queue id, then list words (GPU_L_ ops) up to the record's end. The id with GPU_EXECUTE_LATE: the app waits for the
// counts its queries resolve, and for what the list writes to a GPU_RESOURCE_READ_LATE buffer, by GPU_H_SETTLED, so the
// back end may read on before they are there
#define GPU_R_EXECUTE 5
#define GPU_EXECUTE_LATE 0x80000000u
// fence guest address lo, value lo, value hi, fence address hi: write it once all work before is done
#define GPU_R_SIGNAL 6
// fence guest address lo, value lo, value hi, fence address hi: later records wait for it
#define GPU_R_WAIT 7
// resource id, frame token lo, token hi, sync interval
#define GPU_R_PRESENT 8
// a mark for traces: bytes of text follow. "shot <name>": the page saves the frame presented last under that name
#define GPU_R_MARK 9

// ---- explicit records: a front end that is not Direct3D 12 says what WebGPU should do, in WebGPU's own terms.
// Direct3D 9 (rt/windows-x86/d3d9_gpu.c) is the first: no root signatures, no pipeline-state descriptions, no command
// lists. It shares GPU_R_RESOURCE / GPU_R_DESTROY (buffers and textures, without guest backing), GPU_R_PRESENT and
// GPU_R_MARK with the records above, and with them the ids, the DXGI format numbers and the D3D12 numbers of
// blend factors, blend operations, comparisons and address modes (Direct3D 9's own are the same numbers).
// All of them are run in order: a write lands before the draws recorded after it and after the ones before.
// id, bytes of text, then the WGSL text. A module has one entry point, `main`
#define GPU_R_SHADER 10
// id, address mode u, v, w (1 repeat, 2 mirror, 3 clamp), magnification filter, minification filter, mip filter
// (0 nearest, 1 linear), largest anisotropy, largest level of detail (float bits)
#define GPU_R_SAMPLER 11
// id, vertex shader id, fragment shader id, topology (GPU_L_TOPOLOGY's numbers: 1 points ... 5 triangle strip; with
// GPU_PIPELINE_STRIP32, a strip whose indexed draws have 32-bit indices: in WebGPU the width of a strip's indices is
// the pipeline's, and a draw with the other width is refused with its whole pass),
// cull (0 none, 1 front, 2 back), front face (0 counter-clockwise, 1 clockwise),
// colour target format (DXGI; 0: none), colour write mask, blending on, source, destination, operation, and the
// same three for alpha,
// depth format (DXGI; 0: none), depth comparison, depth write, depth bias (signed), slope-scaled bias (float bits),
// binding count, vertex buffer count, attribute count, the stencil test on (0 or 1); then
//   a binding: number in group 0, kind (GPU_BIND_*), least size in bytes (a uniform block)
//   a vertex buffer: stride, step (0 a vertex, 1 an instance)
//   an attribute: shader location, vertex buffer, offset, format (DXGI)
//   with the stencil test on: the front face, the back face (each: what a pixel that fails does to the stencil, one that
//   passes it and fails the depth test, one that passes both, D3D12_STENCIL_OP's numbers, and the comparison, 4 bits
//   each from the lowest on), and the read mask | write mask << 8
// The bind layout is exactly these bindings: a draw gives one resource for each, in this order.
#define GPU_R_PIPELINE 12
#define GPU_PIPELINE_WORDS 24
#define GPU_PIPELINE_STRIP32 0x100
#define GPU_BIND_UNIFORM 1
#define GPU_BIND_TEXTURE_2D 2
#define GPU_BIND_TEXTURE_3D 3
#define GPU_BIND_SAMPLER 4
#define GPU_BIND_TEXTURE_CUBE 5
// buffer id, offset, bytes, mode (GPU_WRITE_*), then the bytes
#define GPU_R_WRITE_BUFFER 13
// the bytes replace what earlier draws read: those draws still see the old bytes
#define GPU_WRITE_ORDERED 0
// the bytes are ones no earlier draw read (Direct3D's NOOVERWRITE)
#define GPU_WRITE_APPEND 1
// nothing of the buffer's old contents is needed after this (Direct3D's DISCARD): the back end may hand out new storage
#define GPU_WRITE_DISCARD 2
// texture id, mip level, x, y, z, width, height, depth, bytes a row, then the rows (depth slices one after another)
#define GPU_R_WRITE_TEXTURE 14
// A render pass begins (the one before ends): colour texture id, its mip level, depth texture id (0: none),
// flags (GPU_PASS_*), clear colour r g b a (float bits), clear depth (float bits), clear stencil.
// What is not cleared is loaded. The viewport and the scissor rectangle stay as GPU_R_VIEWPORT last set them.
#define GPU_R_PASS 15
#define GPU_PASS_CLEAR_COLOR 1
#define GPU_PASS_CLEAR_DEPTH 2
#define GPU_PASS_CLEAR_STENCIL 4
// x, y, width, height, least depth, greatest depth (float bits), then the scissor rectangle: x, y, width, height
#define GPU_R_VIEWPORT 16
// One draw in the pass: pipeline id, flags (GPU_DRAW_*), count (indices or vertices), instances, first (index or
// vertex), base vertex (signed), first instance, index buffer id, offset into it in bytes, vertex buffer count,
// binding count, uniform bytes; then
//   a vertex buffer: buffer id, offset in bytes
//   a binding, in the pipeline's order: the texture's or the sampler's id (0 for the uniform block)
//   the uniform block's bytes
#define GPU_R_DRAW 17
#define GPU_DRAW_WORDS 12
#define GPU_DRAW_INDEXED 1
#define GPU_DRAW_INDEX32 2
// the stencil test's reference value, in the flags from this bit on (a pipeline with the test on reads it)
#define GPU_DRAW_STENCIL_REF_SHIFT 8
// A texture's pixels back into guest memory (Direct3D 9's GetRenderTargetData): texture id, mip level, layer,
// width, height, bytes a row in guest memory, guest address lo, hi. Everything recorded before it has run when the back
// end moves past it, and the bytes are there: the writer waits with rt_gpu_drain. A back end without pixels (null)
// leaves the bytes as they are.
#define GPU_R_READ_TEXTURE 18

// queue id: a queue submission begins (Vulkan's vkQueueSubmit). The command lists up to the next read what the app
// wrote before it: a write after it is not for them (Vulkan's host writes are made visible by the submit). The back
// end compares a large mapped buffer with its copy once in a submission, not once in each of its lists.
#define GPU_R_SUBMIT 19
// stage (the desc's shader field: 0 vertex, 1 pixel), flags (GPU_SHADER_*), bytes, then the container (padded to 4):
// an app made a shader (Direct3D 11's CreateVertexShader, CreatePixelShader). Nothing is drawn with it until a pipeline
// state carries it (GPU_R_PSO, which carries its bytes again); a back end may compile it ahead, or pass over the record
#define GPU_R_SHADER_MADE 20
// the acceleration structure at an address ends (GPU_L_RAYS_BUILD): address lo, hi. The back end lets go of its own
#define GPU_R_RAYS_END 21
// a raytracing pipeline (Direct3D 12's state object): id, global root signature's id (0: none), bytes of the text, bytes of
// the libraries, then the text and the libraries (DXIL containers), each padded to 4. The text has a line a part, its
// words separated by a tab:
//   library <bytes>                                  in the order they follow in
//   shader <index> <name> <library> <its name there>   an export; the index is what its identifier says
//   hit <index> <name> <any hit> <closest hit> <intersection>   a hit group (- for none)
//   local <root signature id> <name>                 the name's local root signature
//   depth <n>                                        how deep its rays go (1: a ray's shaders trace none)
// A shader identifier is GPU_RAYS_IDENTIFIER, the state object's id, the index, and 5 words of 0
#define GPU_R_RAYS_PIPELINE 22
#define GPU_RAYS_IDENTIFIER 0x52444950
// the shader's pipeline states have root signatures that give the vertex and the pixel stage parameters of their own
// (Direct3D 11's)
#define GPU_SHADER_STAGES_APART 1

// ---- command list words: [u16 op | u16 words of payload << 16][payload] ----
// a target's clear: the view's descriptor words (8), of which every slice is cleared (word 7: how many, all ones: to the
// last), then a colour's four floats; or a depth and stencil view's: which (1 depth, 2 stencil), the depth, the stencil.
// Then, when only parts are cleared: left, top, right, bottom of each rectangle (signed, in the level's pixels)
#define GPU_L_CLEAR_RTV 1
#define GPU_L_CLEAR_DSV 2
#define GPU_L_SET_RTS 3
// count, then x, y, width, height, least depth, greatest depth (float bits) for each (the first is used). A pipeline
// whose shaders are SPIR-V may have a negative height (Vulkan's flipped viewport, VK_KHR_maintenance1): the back end
// draws it with the viewport made positive (y + height, -height) and the vertex shader's y not negated (pisco_ysign +1)
#define GPU_L_VIEWPORTS 4
#define GPU_L_SCISSORS 5
#define GPU_L_PSO 6
#define GPU_L_TOPOLOGY 7
#define GPU_L_ROOTSIG 8
#define GPU_L_TABLE 9
#define GPU_L_CONSTANTS 10
#define GPU_L_ROOT_VIEW 11
#define GPU_L_VB 12
#define GPU_L_IB 13
#define GPU_L_DRAW 14
#define GPU_L_DRAW_INDEXED 15
#define GPU_L_COPY_BUFFER 16
#define GPU_L_COPY_TEXTURE 17
#define GPU_L_COPY_RESOURCE 18
#define GPU_L_BLEND_FACTOR 19
#define GPU_L_STENCIL_REF 20
#define GPU_L_DISPATCH 21
// no words: what follows sees what the dispatches before it wrote (a Direct3D 12 barrier of an unordered access). Only a host
// that runs a pass's dispatches side by side needs it: WebGPU has each wait for the last (docs/spec/host.md)
#define GPU_L_BARRIER 22
// D3D12.X: memory as the GPU sees it is guest memory (UMA). These run in order with the list's other work,
// once the work before them is done. Addresses are guest addresses (lo, hi).
// address lo hi, value lo hi, bytes (4 or 8), 1: write a GPU timestamp instead of the value. This one and the next two take one word
// more, 1: it is about a query's words, which say nothing of other memory. Bytes the GPU still owes the app elsewhere are not
// waited for then (an event's or a fence's word is not such a one: what was written before it must be there with it)
#define GPU_L_MEM_WRITE 23
// address lo hi, bytes lo hi, 32-bit value
#define GPU_L_MEM_FILL 24
// destination lo hi, source lo hi, bytes lo hi
#define GPU_L_MEM_COPY 25
// address lo hi, comparison (D3D12_COMPARISON_FUNC), reference lo hi, mask lo hi, bytes (4 or 8): later work waits for it
#define GPU_L_MEM_WAIT 26
// index address lo hi, DXGI format, index count: DrawIndexedX, indices straight from memory
#define GPU_L_DRAW_INDEXED_X 27
// depth bias, clamp, slope (float bits): RSSetDepthBiasX; all zero turns the override off
#define GPU_L_DEPTH_BIAS 28
// query heap id, query type, index[, 1: the count goes on from where it was (a query counting across two submissions,
// Direct3D 11's); without it, from 0]
#define GPU_L_QUERY_BEGIN 29
#define GPU_L_QUERY_END 30
// query heap id, query type, first, count, destination resource id, offset lo hi
#define GPU_L_QUERY_RESOLVE 31
// the next n words were run before (KickoffX): only their state counts now. n
#define GPU_L_REPLAY 32
// a multisampled subresource resolved into a single-sampled one (the average of its samples): destination id,
// subresource, source id, subresource, DXGI format
#define GPU_L_RESOLVE 33
// a texture's levels made from the level above each, a box filter (Direct3D 11's GenerateMips): texture id, DXGI
// format of the view, first mip (the one kept), mip count, first slice, slice count
#define GPU_L_GENERATE_MIPS 34
// an unordered access view filled with one value (ClearUnorderedAccessViewUint / Float): the view's descriptor words
// (8), the four values (u32, or float bits), 1 when they are floats. A texture's, or a buffer's (Direct3D 12's; Direct3D
// 11's front end fills a buffer's guest memory instead)
#define GPU_L_CLEAR_UAV 35
// a draw whose arguments the GPU reads from a buffer, where a compute shader may have written them (Direct3D 11's
// DrawInstancedIndirect): buffer resource id, byte offset into it lo, hi (a multiple of 4). There: vertex count,
// instance count, first vertex, first instance (u32 each; WebGPU's drawIndirect reads the same words)
#define GPU_L_DRAW_INDIRECT 36
// the same for an indexed draw (DrawIndexedInstancedIndirect): index count, instance count, first index, base vertex
// (signed), first instance (WebGPU's drawIndexedIndirect)
#define GPU_L_DRAW_INDEXED_INDIRECT 37
// a dispatch whose group counts the GPU reads from a buffer (DispatchIndirect): buffer resource id, offset lo, hi;
// there: x, y, z (WebGPU's dispatchWorkgroupsIndirect)
#define GPU_L_DISPATCH_INDIRECT 38
// the app writes bytes of a GPU_RESOURCE_WRITE_ONLY or GPU_RESOURCE_REPORTED buffer: buffer resource id, offset lo,
// hi, bytes lo, hi, keep. They are the backing's again: what the back end sent or held of them is old. keep 1: the app
// writes only some of them, so what the GPU wrote of them is read back into the backing first, and the front end waits
// for that. A report of a write already made (keep 0) comes after the write and before the work that reads the bytes
#define GPU_L_BUFFER_HOME 39
// a region of a texture drawn into a region of another, scaled (Vulkan's vkCmdBlitImage): destination id, subresource,
// x0, y0, x1, y1, source id, subresource, x0, y0, x1, y1 (signed; x1 < x0 or y1 < y0 mirrors), filter (0 nearest, 1
// linear). The destination's format can be drawn into; the source's is sampled as a float
#define GPU_L_BLIT 40
// the GPU's time once the work before this in the ring is done (Direct3D 11's timestamp query; only to a back end with
// GPU_FEATURE_TIMESTAMP): destination buffer id, offset lo, hi. Nanoseconds (u64) on one line that never goes back,
// written as a query's count is (GPU_H_SETTLED)
#define GPU_L_TIMESTAMP 41
// An acceleration structure built (only to a back end with GPU_FEATURE_RAYS): destination address lo, hi, source address
// lo, hi (an update of what is there, which has the same geometry with vertices elsewhere; 0: built anew), kind (0: of
// instances, 1: of geometry), the API's build flags (1 may be updated, 2 may be compacted, 4 fast to trace, 8 fast to
// build, 16 little memory), a count, a word of 0. The structure itself is the back end's: it is known by the destination's
// address, and the bytes there stay as they are. Of geometry: `count` times GPU_RAYS_WORDS words: type (0 triangles, 1
// boxes), flags (1 opaque, 2 its any-hit once), transform address lo, hi (0: none; three rows of four floats), index
// format (DXGI: 57 R16_UINT, 42 R32_UINT, 0: none), vertex format (DXGI), index count, vertex count, indices lo, hi, vertices
// lo, hi, bytes from a vertex to the next. Of instances: address lo, hi of `count` instances of 64 bytes, as both
// APIs have them (the 3x4 transform, 24 bits of index and 8 of mask, 24 of record offset and 8 of flags, the address
// of the structure), then 1 where that is an array of their addresses. They are read as the list reaches the build
#define GPU_L_RAYS_BUILD 42
#define GPU_RAYS_WORDS 13
// address lo, hi, of a structure lo, hi: the structure at the second has the first for an address too, as it is now
#define GPU_L_RAYS_COPY 43
// address lo, hi, then words: they are written to the buffer there as the list reaches this
#define GPU_L_PUT 44
// a raytracing pipeline's id: the one GPU_L_RAYS_DISPATCH runs
#define GPU_L_RAYS_PIPELINE 45
// rays dispatched, Direct3D 12's DispatchRays: the ray generation shader's record (address lo, hi, bytes lo, hi), the miss
// shaders' records, the hit groups' and the callable shaders' (each: address lo, hi, bytes lo, hi, stride lo, hi), width,
// height, depth. Compute's root signature and arguments are what the shaders see. The records are read as the list reaches it
#define GPU_L_RAYS_DISPATCH 46

// ---- descriptors: 32-byte records the front end writes into descriptor heaps in guest memory ----
#define GPU_DESC_BYTES 32
#define GPU_D_NONE 0
#define GPU_D_RTV 1
#define GPU_D_DSV 2
#define GPU_D_SRV 3
#define GPU_D_UAV 4
#define GPU_D_CBV 5
#define GPU_D_SAMPLER 6
#define GPU_D_RAYS 7
#define GPU_VIEW_REST_SHIFT 8
// view words: kind, resource id, format, view dimension, first mip, mip count, first slice, slice count
// a buffer's view (dimension 1): kind, resource id, format, 1, first element, element count, bytes an element (0: the
// format's), then the API's flags in the low 8 bits (1: raw) and, from bit GPU_VIEW_REST_SHIFT on, the rest: bytes to add
// to the first element's place, which is the first element times the bytes an element, plus the rest. Direct3D 11's
// front end sets it: a buffer's copies (slots) are a multiple of 256 bytes apart, and elements of 12 bytes do not divide
// that. It is 0 from the others, and in a view that GPU_L_CLEAR_UAV names
// CBV: kind, 0, va lo, va hi, size
// rays, an acceleration structure of instances: kind, 0, its address lo, hi (0: a structure of nothing, which no ray hits)
// sampler: kind, filter, address u, address v, address w, max anisotropy, comparison, max lod (float bits)

// a fence object's completed value (u64) sits at this offset from the object's address
#define GPU_FENCE_VALUE 32
