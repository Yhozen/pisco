// SPDX-License-Identifier: GPL-2.0-or-later
// Plays the app's mixer ring (rt/mixer.c has its header: 16 words, then stereo float frames) from shared memory,
// keeping a little behind the writer.
// The mixer goes by the computer's clock and this by the sound card's, and the two differ by some millionths. So this
// says how many frames the mixer has to mix beyond its clock (header word 8), slowly enough that the frames between
// the two stay about LEAD. No sample is changed, left out or played twice for it: the mixer mixes a little more or
// less of the app's sound in a second of the computer's clock.
const LEAD = 2400;         // frames between the two (50 ms), as rt/mixer.c
const SETTLE = 10;         // seconds in which a difference would be made up at the speed it starts with
const FASTEST = 0.002;     // at most so much more or less than the clock: 96 frames a second
const KEPT = 7200;         // frames at most kept between the two after the mixer was late (150 ms)
class Ring extends AudioWorkletProcessor {
  constructor() {
    super();
    this.port.onmessage = (e) => {
      const { buffer, addr } = e.data; this.u32 = new Uint32Array(buffer, addr, 16); this.cap = this.u32[2]; this.rate = this.u32[3];
      this.data = new Float32Array(buffer, addr + 64, this.cap * 2); this.read = -1;
      this.goal = LEAD; this.mean = LEAD; this.seen = -1; this.stood = 0; this.after = 0;
      this.more = new Int32Array(buffer, addr, 16)[8];   // (not 0 when a worklet before this one had the ring)
    };
  }
  // before `n` frames are read, with `level` frames between the two
  hold(w, level, n) {
    if (this.u32[5]) return;   // a virtual clock: the app says what is mixed
    // the mixer stands (its clock is held in a long frame): how far it is ahead then says nothing
    if (w !== this.seen) { this.seen = w; this.stood = 0; } else if ((this.stood += n) > this.rate / 5) return;
    // a mixer that was late mixes all it missed at once, and is further ahead by the silence played meanwhile. That
    // is kept, so that the same delay is not heard again
    if (level < n) this.after = this.rate / 10;
    else if (this.after > 0) { this.after -= n; this.goal = Math.max(this.goal, Math.min(level, KEPT)); }
    this.mean += (level - this.mean) * n / this.rate;   // over about a second: the mixer and the card both go in steps
    this.more += n * Math.max(-FASTEST, Math.min(FASTEST, (this.goal - this.mean) / (SETTLE * this.rate)));
    Atomics.store(this.u32, 8, Math.round(this.more));
  }
  process(inputs, outputs) {
    const out = outputs[0], n = out[0].length;
    if (!this.u32) return true;
    const w = Atomics.load(this.u32, 0);
    if (this.read < 0 || w - this.read > this.cap / 2 || this.read > w) { this.read = Math.max(0, w - LEAD); this.goal = LEAD; this.mean = LEAD; }
    this.hold(w, w - this.read, n);
    for (let i = 0; i < n; i++) {
      if (this.read >= w) { out[0][i] = 0; if (out[1]) out[1][i] = 0; continue; }
      const at = this.read % this.cap; out[0][i] = this.data[2 * at]; if (out[1]) out[1][i] = this.data[2 * at + 1]; this.read++;
    }
    Atomics.store(this.u32, 1, this.read);
    return true;
  }
}
registerProcessor('pisco-ring', Ring);
