// SPDX-License-Identifier: GPL-2.0-or-later
// How a Node program of ours ends: leave(code) in place of process.exit(code), once it has done its work. The code and
// the output are process.exit's; what differs is that it ends every time.
//
// process.exit waits for V8's worker threads, which compile hot functions. One whose compile finds the heap at its
// limit asks the main thread for a garbage collection and waits for it, and the main thread, in process.exit, makes
// none: the program has said everything and stays for ever (nodejs/node#67596; two CI runs were ended by a time limit
// so). Letting the event loop run dry instead (process.exitCode) hangs too, when such compiles hold every worker thread. So
// the collection is made here, first: it lets go a thread that waits for one, and leaves room (megabytes) for what a
// compile under way still makes (kilobytes). No function gets hot after it. It takes a few milliseconds.
import v8 from 'node:v8'; import vm from 'node:vm';

export function leave(code) {
  try { v8.setFlagsFromString('--expose-gc'); vm.runInNewContext('gc')(); } catch { /* no V8 (the Bun host), or one without it: as before */ }
  process.exit(code);
}
