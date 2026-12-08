// SPDX-License-Identifier: GPL-2.0-or-later
import { Effect, FileSystem, Path } from "effect";
import { sha256Hex } from "./objects.ts";

export const smokeFile = (): Uint8Array => {
  const lines: Array<string> = [];

  for (let line = 0; line < 8192; line++) {
    lines.push(`pisco smoke test, line ${line}, ${(line * 2_654_435_761) % 4_294_967_296}\n`);
  }

  return new TextEncoder().encode(lines.join(""));
};

export const smokeKey = (): string => `files/sha256/${sha256Hex(smokeFile())}`;

export const writeSmokeTree = Effect.fn("writeSmokeTree")(function* (root: string) {
  const fs = yield* FileSystem.FileSystem;
  const path = yield* Path.Path;
  const key = smokeKey();
  yield* fs.makeDirectory(path.join(root, path.dirname(key)), { recursive: true });
  yield* fs.writeFile(path.join(root, key), smokeFile());

  return key;
});
