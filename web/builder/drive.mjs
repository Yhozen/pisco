// SPDX-License-Identifier: GPL-2.0-or-later
// An image the builder made, kept as a web server serves one (docs/spec/image.md#an-image-over-http, as
// tools/web-export.mjs writes it): below images/<app>/<v>/ its index.json, the manifest, the config and the module
// under blobs/sha256/, and drive.json (web/image.mjs's driveIndex): the file layers stacked, each file by its sha256,
// its bytes once in files/sha256/<hex>. The file layers' tars are not kept: drive.json and the files are what the
// player reads. The index is removed first and written last: an image is there once its index is.
import { manifestOf, checkManifest, checkConfig, blobPath, parseTar, Drive, driveIndex, pieceHashes, CASE_SENSITIVE, MEDIA } from '../image.mjs';
import { sha256 } from '../sha256.mjs';
const utf8 = new TextDecoder();

// read(rel): the bytes of a file of the OCI image (pisco's out folder, in memory); store: opfs.mjs's Store
export async function keepImage(store, read, version) {
  const json = (d) => { const b = read(blobPath(d)); if (`sha256:${sha256(b)}` !== d) throw new Error(`image: blob ${d} does not have that digest`); return JSON.parse(utf8.decode(b)); };
  const indexBytes = read('index.json'), desc = manifestOf(JSON.parse(utf8.decode(indexBytes)));
  const manifest = json(desc.digest), { layers, module } = checkManifest(manifest), config = checkConfig(json(manifest.config.digest));
  const name = config.name, at = `images/${name}/${version}`;
  if (!/^[a-z0-9][a-z0-9._-]*$/.test(name)) throw new Error(`image: ${name} is not an app's name`);
  // (an image of this app and version kept before is not there from now until its new index is written)
  await store.remove(`${at}/index.json`);
  for (const d of new Set([desc.digest, manifest.config.digest, ...manifest.layers.filter((l) => l.mediaType === MEDIA.module).map((l) => l.digest)])) {
    const b = read(blobPath(d));
    if (`sha256:${sha256(b)}` !== d) throw new Error(`image: blob ${d} does not have that digest`);
    if (!(await store.has(`${at}/${blobPath(d)}`, b.length))) await store.write(`${at}/${blobPath(d)}`, b);
  }
  const drive = new Drive(layers.map((l) => {
    const b = read(blobPath(l.digest));
    if (`sha256:${sha256(b)}` !== l.digest) throw new Error(`image: layer ${l.digest} does not have that digest`);
    const r = (o, n) => b.subarray(o, o + n);
    return { entries: parseTar(r, b.length), read: r };
  }), { caseSensitive: CASE_SENSITIVE.has(config.os) });
  const files = new Map();
  const index = driveIndex(drive, (node) => { const b = node.read(node.offset, node.size), h = sha256(b); files.set(h, b); return h; },
    (node) => pieceHashes(node.read(node.offset, node.size), sha256));
  let fresh = 0, bytes = 0;
  for (const [h, b] of files) { bytes += b.length; if (!(await store.has(`files/sha256/${h}`, b.length))) { await store.write(`files/sha256/${h}`, b); fresh++; } }
  await store.write(`${at}/drive.json`, new TextEncoder().encode(JSON.stringify(index)));
  await store.write(`${at}/index.json`, indexBytes);
  return { app: name, at, manifest: desc.digest, entries: index.entries.length, files: files.size, bytes, fresh, module: module.digest };
}
