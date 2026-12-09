// SPDX-License-Identifier: GPL-2.0-or-later
// What the store reads and removes of the builder's OPFS (kept.ts), over a folder held in memory that answers as the
// browser's does: two apps that share a file, a removal, the space, the builds written down, a file kept.
import { assert, describe, it } from "@effect/vitest";
import { Effect } from "effect";
import { createHash } from "node:crypto";
import {
  builtApps,
  compilerKept,
  freeCompiler,
  inputKept,
  keepInput,
  lastJob,
  markJob,
  removeApp,
  spaceOf,
} from "../src/kept.ts";
import { MemoryFolder } from "./memory.ts";

const drive = (files: Record<string, number>) =>
  JSON.stringify({
    schema: 1,
    entries: [
      { path: "a", type: "d" },
      ...Object.entries(files).map(([sha256, size]) => ({ path: sha256, type: "f", sha256, size })),
    ],
  });

// hello32 and Doom built in this browser; they share the file `shared` (100 bytes).
const twoApps = () => {
  const root = new MemoryFolder();
  const top = "pisco-build";
  root.put(`${top}/images/hello32/0.3.0/index.json`, "{}");
  root.put(`${top}/images/hello32/0.3.0/drive.json`, drive({ shared: 100, mine: 10 }));
  root.put(`${top}/images/hello32/0.3.0/blobs/sha256/m`, new Uint8Array(5));
  root.put(`${top}/images/doom/0.3.0/index.json`, "{}");
  root.put(`${top}/images/doom/0.3.0/drive.json`, drive({ shared: 100, wad: 1000 }));
  root.put(`${top}/files/sha256/shared`, new Uint8Array(100));
  root.put(`${top}/files/sha256/mine`, new Uint8Array(10));
  root.put(`${top}/files/sha256/wad`, new Uint8Array(1000));
  // An image half written: no index yet, so not an app.
  root.put(`${top}/images/tag/0.3.0/drive.json`, drive({ other: 7 }));

  return root;
};

const promise = <A>(f: () => Promise<A>) => Effect.promise(f);

// Node's SHA-256, fed as the page feeds web/sha256.mjs's.
const hasher = () => {
  const hash = createHash("sha256");

  return {
    update: (bytes: Uint8Array) => {
      hash.update(bytes);
    },
    hex: () => hash.digest("hex"),
  };
};

const hexOf = (text: string) => createHash("sha256").update(text).digest("hex");

describe("what the builder keeps", () => {
  it.effect("the apps built: an image counts once its index is there; what removing it gives back", () =>
    Effect.gen(function* () {
      const apps = yield* promise(() => builtApps(twoApps()));
      const byName = new Map(apps.map((app) => [app.app, app]));

      assert.deepStrictEqual([...byName.keys()].toSorted(), ["doom", "hello32"]);
      assert.deepStrictEqual(byName.get("hello32"), {
        app: "hello32",
        version: "0.3.0",
        bytes: 115,
        own: 15,
        play: "/play/0.3.0/?app=hello32&from=opfs",
      });
      assert.strictEqual(byName.get("doom")?.own, 1000);
    }),
  );

  it.effect("an app removed: its image, and the files no other app uses; a shared file stays", () =>
    Effect.gen(function* () {
      const root = twoApps();
      const given = yield* promise(() => removeApp(root, "hello32", "0.3.0"));

      // its blob (5), its index (2), its drive.json, and the file only it used (10)
      assert.strictEqual(given, 5 + 2 + drive({ shared: 100, mine: 10 }).length + 10);

      const left = root.paths();
      assert.notInclude(left, "pisco-build/files/sha256/mine");
      assert.include(left, "pisco-build/files/sha256/shared");
      assert.include(left, "pisco-build/files/sha256/wad");
      assert.isFalse(left.some((path) => path.startsWith("pisco-build/images/hello32")));
      assert.deepStrictEqual(
        (yield* promise(() => builtApps(root))).map(({ app }) => app),
        ["doom"],
      );
    }),
  );

  it.effect("a file an image still being written names stays: the build writing it took it as there", () =>
    Effect.gen(function* () {
      const root = twoApps();
      root.put("pisco-build/images/tag/0.3.0/drive.json", drive({ mine: 10 }));
      yield* promise(() => removeApp(root, "hello32", "0.3.0"));

      assert.include(root.paths(), "pisco-build/files/sha256/mine");
    }),
  );

  it.effect("one version removed; another of the same app stays", () =>
    Effect.gen(function* () {
      const root = twoApps();
      root.put("pisco-build/images/hello32/0.4.0/index.json", "{}");
      root.put("pisco-build/images/hello32/0.4.0/drive.json", drive({ mine: 10 }));
      yield* promise(() => removeApp(root, "hello32", "0.3.0"));

      assert.include(root.paths(), "pisco-build/files/sha256/mine");
      assert.deepStrictEqual(
        (yield* promise(() => builtApps(root))).map(({ app, version }) => `${app} ${version}`).toSorted(),
        ["doom 0.3.0", "hello32 0.4.0"],
      );
    }),
  );

  it.effect("the compiler and the cache freed; the apps stay", () =>
    Effect.gen(function* () {
      const root = twoApps();
      root.put("pisco-build/toolchain/c", new Uint8Array(3));
      root.put("pisco-build/cache/lift/x.o", new Uint8Array(2));
      yield* promise(() => freeCompiler(root));

      const left = root.paths();
      assert.isFalse(
        left.some((path) => path.startsWith("pisco-build/toolchain") || path.startsWith("pisco-build/cache")),
      );
      assert.include(left, "pisco-build/images/doom/0.3.0/index.json");
    }),
  );

  it.effect("a build the store ended itself is written down cancelled", () =>
    Effect.gen(function* () {
      const root = new MemoryFolder();
      root.put("pisco-build/jobs/j.json", JSON.stringify({ id: "j", app: "hello32", state: "running", started: "x" }));
      yield* promise(() => markJob(root, "j", "cancelled"));

      assert.deepStrictEqual(yield* promise(() => lastJob(root, "hello32", false)), {
        id: "j",
        app: "hello32",
        state: "cancelled",
      });
      assert.deepStrictEqual(root.paths(), ["pisco-build/jobs/j.json"]);
    }),
  );

  it.effect("the space, by part", () =>
    Effect.gen(function* () {
      const root = new MemoryFolder();
      root.put("pisco-build/images/hello32/0.3.0/index.json", "{}");
      root.put("pisco-build/files/sha256/f", new Uint8Array(100));
      root.put("pisco-build/toolchain/c", new Uint8Array(3000));
      root.put("pisco-build/cache/lift/x.o", new Uint8Array(200));
      root.put("pisco-build/inputs/sha256/i", new Uint8Array(70));

      assert.deepStrictEqual(yield* promise(() => spaceOf(root)), {
        apps: 102,
        compiler: 3000,
        cache: 200,
        inputs: 70,
      });
    }),
  );

  it.effect("a build that says it runs, with no lock held in this browser, was stopped by a closed tab", () =>
    Effect.gen(function* () {
      const root = new MemoryFolder();

      const job = (id: string, started: string, state: string) =>
        root.put(`pisco-build/jobs/${id}.json`, JSON.stringify({ id, app: "hello32", state, started }));

      job("a", "2026-12-08T10:00:00Z", "done");
      job("b", "2026-12-08T11:00:00Z", "running");

      root.put(
        "pisco-build/jobs/c.json",
        JSON.stringify({ id: "c", app: "doom", state: "failed", started: "2026-12-09" }),
      );

      assert.deepStrictEqual(yield* promise(() => lastJob(root, "hello32", false)), {
        id: "b",
        app: "hello32",
        state: "interrupted",
      });
      assert.strictEqual((yield* promise(() => lastJob(root, "hello32", true)))?.state, "running");
      assert.isNull(yield* promise(() => lastJob(root, "tag", false)));
    }),
  );

  it.effect("a file kept: by its sha256, written whole, nothing left under another name", () =>
    Effect.gen(function* () {
      const root = new MemoryFolder();
      const hex = hexOf("MZ installer");
      yield* promise(() => keepInput(root, new Blob(["MZ installer"]), hex, hasher()));

      assert.deepStrictEqual(root.paths(), [`pisco-build/inputs/sha256/${hex}`]);
      assert.strictEqual(yield* promise(async () => (await inputKept(root, hex))?.text()), "MZ installer");
      assert.isNull(yield* promise(() => inputKept(root, "0000")));
    }),
  );

  it.effect("a file that is not the sha256 it was given is not kept, under any name", () =>
    Effect.gen(function* () {
      const root = new MemoryFolder();
      const hex = hexOf("MZ installer");

      const refused = yield* Effect.flip(
        Effect.tryPromise(() => keepInput(root, new Blob(["MZ installer, changed"]), hex, hasher())),
      );

      assert.match(String(refused.cause), /it is not/);
      assert.deepStrictEqual(root.paths(), []);
    }),
  );

  it.effect("the compiler is kept when every part is there at its size", () =>
    Effect.gen(function* () {
      const root = new MemoryFolder();
      root.put("pisco-build/toolchain/aa", new Uint8Array(4));
      root.put("pisco-build/toolchain/bb", new Uint8Array(2));

      assert.isTrue(
        yield* promise(() =>
          compilerKept(root, [
            { sha256: "aa", size: 4 },
            { sha256: "bb", size: 2 },
          ]),
        ),
      );
      assert.isFalse(
        yield* promise(() =>
          compilerKept(root, [
            { sha256: "aa", size: 4 },
            { sha256: "bb", size: 3 },
          ]),
        ),
      );
      assert.isFalse(yield* promise(() => compilerKept(root, [{ sha256: "cc", size: 1 }])));
    }),
  );
});
