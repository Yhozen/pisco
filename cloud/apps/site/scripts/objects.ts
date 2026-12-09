// SPDX-License-Identifier: GPL-2.0-or-later
import { createHash } from "node:crypto";
import { gzipSync } from "node:zlib";
import { Effect, FileSystem, Path, Schema } from "effect";
import { compressedKey, isImmutableKey, isServableKey } from "../src/paths.ts";

export class TreeError extends Schema.TaggedError<TreeError>()("TreeError", {
  message: Schema.String,
}) {}

export interface SiteObject {
  readonly key: string;
  readonly body: Uint8Array;
  readonly contentType: string;
  readonly immutable: boolean;
  readonly compressed: Uint8Array | undefined;
  readonly gzipped: Uint8Array;
}

const byExtension = new Map([
  [".avif", "image/avif"],
  [".cast", "text/plain; charset=utf-8"],
  [".css", "text/css; charset=utf-8"],
  [".html", "text/html; charset=utf-8"],
  [".ico", "image/x-icon"],
  [".jpg", "image/jpeg"],
  [".js", "text/javascript; charset=utf-8"],
  [".json", "application/json"],
  [".mjs", "text/javascript; charset=utf-8"],
  [".mp4", "video/mp4"],
  [".png", "image/png"],
  [".svg", "image/svg+xml"],
  [".txt", "text/plain; charset=utf-8"],
  [".wasm", "application/wasm"],
  [".webm", "video/webm"],
  [".webp", "image/webp"],
  [".wgsl", "text/plain; charset=utf-8"],
  [".woff2", "font/woff2"],
]);

const wasmMagic = [0x00, 0x61, 0x73, 0x6d];

const isWasm = (body: Uint8Array): boolean => wasmMagic.every((byte, index) => body[index] === byte);

const sniff = (body: Uint8Array): string => {
  if (isWasm(body)) {
    return "application/wasm";
  }

  if (body[0] === 0x7b) {
    try {
      JSON.parse(new TextDecoder("utf-8", { fatal: true }).decode(body));

      return "application/json";
    } catch {
      return "application/octet-stream";
    }
  }

  return "application/octet-stream";
};

// A name with no extension is typed by its bytes: an image's blob (a module, or a document), and a file named by its
// sha256 that is a module (a part of the page's builder, play/<v>/builder.json), so that a browser compiles it as it
// arrives. Any other file of a drive is octet-stream, whatever it holds.
const typeOfUnnamed = (key: string, body: Uint8Array): string => {
  if (key.startsWith("images/")) {
    return sniff(body);
  }

  return key.startsWith("files/") && isWasm(body) ? "application/wasm" : "application/octet-stream";
};

export const contentTypeOf = (key: string, extension: string, body: Uint8Array): string =>
  byExtension.get(extension) ?? typeOfUnnamed(key, body);

export const worthCompressing = (raw: Uint8Array, compressed: Uint8Array): boolean =>
  raw.byteLength >= 1024 && compressed.byteLength <= raw.byteLength * 0.9;

export const sha256Hex = (body: Uint8Array): string => createHash("sha256").update(body).digest("hex");

const nameMatchesContent = (key: string, body: Uint8Array) => key.split("/").at(-1) === sha256Hex(body);

export const describeObject = Effect.fnUntraced(function* (key: string, extension: string, body: Uint8Array) {
  if (!isServableKey(key)) {
    return yield* new TreeError({ message: `${key}: not a path the site serves` });
  }

  const immutable = isImmutableKey(key);

  if (immutable && !nameMatchesContent(key, body)) {
    return yield* new TreeError({ message: `${key}: its content's sha256 is not its name` });
  }

  const gzipped = gzipSync(body, { level: 9 });

  const object: SiteObject = {
    key,
    body,
    contentType: contentTypeOf(key, extension, body),
    immutable,
    compressed: worthCompressing(body, gzipped) ? gzipped : undefined,
    gzipped,
  };

  return object;
});

export const keysOfTree = Effect.fnUntraced(function* (root: string) {
  const fs = yield* FileSystem.FileSystem;
  const path = yield* Path.Path;
  const names = yield* fs.readDirectory(root, { recursive: true });
  const files: Array<string> = [];

  for (const name of names) {
    const info = yield* fs.stat(path.join(root, name));

    if (info.type === "File") {
      files.push(name.split(path.sep).join("/"));
    }
  }

  return files.toSorted();
});

export const readObject = Effect.fnUntraced(function* (root: string, key: string) {
  const fs = yield* FileSystem.FileSystem;
  const path = yield* Path.Path;
  const body = yield* fs.readFile(path.join(root, key));

  return yield* describeObject(key, path.extname(key), body);
});

const isPage = (key: string) => key.endsWith(".html");

// What is put, in turn: the content-addressed files, then the rest, then the pages. A page is never there before the
// files it names.
export const uploadOrder = (keys: ReadonlyArray<string>): ReadonlyArray<ReadonlyArray<string>> => [
  keys.filter(isImmutableKey),
  keys.filter((key) => !isImmutableKey(key) && !isPage(key)),
  keys.filter((key) => !isImmutableKey(key) && isPage(key)),
];

export { compressedKey };
