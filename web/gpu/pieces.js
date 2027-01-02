// SPDX-License-Identifier: GPL-2.0-or-later
// A segment's commands in pieces of a few passes, each sent by a submit of its own.
//
// On a Mac, Chrome gives a new picture of a canvas to the screen only once the work submitted last is scheduled, and its GPU
// process does nothing else until then: the page is told of no work that is done, and gets no bytes it reads back. An app that
// waits for a frame's counts before it draws the next one got them up to 24 ms late, and the GPU had nothing to do meanwhile.
// How long the wait is depends on the passes of a submit: 44 and more held the answers back, 22 and fewer did not
// (docs/rendering.md#a-list-in-pieces).
//
// It costs a little too (a third of a millisecond a frame in Shadow of the Tomb Raider's menu), so only an app that asks for
// occlusion counts is cut: one that did within the last frames.
//
// The pieces are kept until the segment ends and are sent then, one after the other: the bytes the segment's work reads are sent
// before the first of them, as before.
export const PASSES = 20, FRAMES = 8;
const SAME = ['clearBuffer', 'copyBufferToBuffer', 'copyBufferToTexture', 'copyTextureToBuffer', 'copyTextureToTexture', 'resolveQuerySet', 'stored'];   // (stored: the native host's)

// How segments are cut. asked: &pieces=, or null: as the device needs it.
// passes: how many a piece has, 0: a segment is one piece; always: also without occlusion counts; counted: the last frame (a
// count of presents) with some; sent, cut: how many pieces, of how many segments
export function piecesOf(device, asked = null) {
  const told = asked != null && asked !== '';
  return { passes: told ? Math.max(0, Math.floor(+asked) || 0) : device.adapterInfo?.vendor === 'apple' ? PASSES : 0, always: told, counted: null, sent: 0, cut: 0 };
}
// whether a segment that begins in this frame is cut, and its encoder
export const cuts = (p, frame) => !!p.passes && (p.always || (p.counted !== null && frame - p.counted <= FRAMES));
export const encoderOf = (device, p, frame) => (cuts(p, frame) ? new Pieces(device, p.passes) : device.createCommandEncoder());

// as a GPUCommandEncoder, but that finish() gives a list of command buffers
export class Pieces {
  constructor(device, passes) { this.device = device; this.passes = passes; this.enc = device.createCommandEncoder(); this.n = 0; this.done = []; }
  pass() { if (this.n === this.passes) { this.done.push(this.enc.finish()); this.enc = this.device.createCommandEncoder(); this.n = 0; } this.n++; return this.enc; }
  beginRenderPass(d) { return this.pass().beginRenderPass(d); }
  beginComputePass(d) { return this.pass().beginComputePass(d); }
  finish() { this.done.push(this.enc.finish()); return this.done; }
}
for (const k of SAME) Pieces.prototype[k] = function (...a) { return this.enc[k](...a); };
