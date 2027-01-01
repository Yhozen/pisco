// SPDX-License-Identifier: GPL-2.0-or-later
// One of the page's translators of Direct3D 12 shaders (dxil-pool.js): the steps are dxil-translate.js's, as on the native host
import { translateDxil } from '../gpu/dxil-translate.js'; import { dxilTools } from '../gpu/dxil-wasm.js';
let tools = null;
onmessage = async ({ data: { start, id, bytes, geometry } }) => {
  if (start) { tools = dxilTools(start); return; }
  try { postMessage({ id, done: await translateDxil(bytes, geometry, tools) }); } catch (e) { postMessage({ id, error: e.message }); }
};
