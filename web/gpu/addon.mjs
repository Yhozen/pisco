// SPDX-License-Identifier: GPL-2.0-or-later
// Where the native host's add-on is (crates/native-gpu; docs/native-host.md), for the threads that take one call of it and
// nothing else of native.mjs.
import fs from 'node:fs'; import path from 'node:path'; import { createRequire } from 'node:module';

const root = path.resolve(import.meta.dirname, '../..');
// PISCO_NATIVE_GPU, else a kit's native/, else a checkout's target/native-gpu/ (crates/pisco/src/kit.rs's native says the same)
export function addonPath() {
  const name = `pisco-native-gpu-${process.platform}-${process.arch}.node`, kits = path.join(root, 'native', name);
  return process.env.PISCO_NATIVE_GPU || (fs.existsSync(kits) ? kits : path.join(root, 'target/native-gpu', name));
}
export const addon = () => createRequire(import.meta.url)(addonPath());
