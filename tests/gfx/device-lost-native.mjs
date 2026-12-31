// SPDX-License-Identifier: GPL-2.0-or-later
// tests/gfx/device-lost.sh's way to lose the native host's device (node --import): it is ended at the second buffer mapped to
// be read, which is the second texture the fixtures read back. The map is asked for first. LOST_MAPS=never: and it is not
// answered, as wgpu leaves a map it could not wait for when the driver itself says that the device is lost. Once the loss is said
// bytes are written to a buffer, which the add-on answers with an error: a program that ends well ends with 0 all the same (web/gpu/native.mjs).
import { addon } from '../../web/gpu/addon.mjs';
const native = addon(), { map, take } = native; let n = 0;
if (!native.lose) { console.log('test: the add-on is too old'); process.exit(0); }
native.take = () => { const said = take(); if (/"what":"lost"/.test(said)) { native.buffer(100000, 16, 8, false, 'made after the loss'); native.writeBuffer(100000, 0, new Uint8Array(16)); } return said; };
native.map = (id, write, at, size) => {
  const now = !write && ++n === 2; if (!now || process.env.LOST_MAPS !== 'never') map(id, write, at, size);
  if (now) { console.log('test: the device is ended'); native.lose(); }
};
