// SPDX-License-Identifier: GPL-2.0-or-later
// node --require ./tests/memories.cjs web/run-node.mjs ...: writes the size in MiB that each WebAssembly memory is made
// with, a line each, to the file MEMORIES names; in the workers too, where a fork's copy is made (web/kernel.mjs).
const fs = require('node:fs');
WebAssembly.Memory = new Proxy(WebAssembly.Memory, {
  construct(made, args) { fs.appendFileSync(process.env.MEMORIES, `${args[0].initial / 16}\n`); return Reflect.construct(made, args); },
});
