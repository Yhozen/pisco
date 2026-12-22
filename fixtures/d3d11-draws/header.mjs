// SPDX-License-Identifier: GPL-2.0-or-later
// node fixtures/d3d11-draws/header.mjs <name>...: pull.asm's shaders as a C header of byte arrays of these names, to stdout
import fs from 'node:fs';
import { assembleAll } from '../../tools/dxbc-wgsl/dxbc-asm.mjs';
import { leave } from '../../web/leave.mjs';
const names = process.argv.slice(2), made = assembleAll(fs.readFileSync(new URL('./pull.asm', import.meta.url), 'utf8'));
if (made.length !== names.length) { console.error(`pull.asm has ${made.length} shaders, not ${names.length}`); leave(1); } else {
  process.stdout.write(made.map((b, i) => `static const unsigned char ${names[i]}[] = {${Array.from(b).join(',')}};\n`).join(''), () => leave(0));
}
