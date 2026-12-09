// SPDX-License-Identifier: GPL-2.0-or-later
// What the store reads and removes of the builder's OPFS (kept.ts), over a folder held in memory that answers as the
// browser's does: two apps that share a file, a removal, the space, the builds written down, a file kept.
import { assert, describe, it } from "@effect/vitest";
import { Effect } from "effect";
import type { Entry, Folder } from "../src/kept.ts";
import { builtApps, compilerKept, inputKept, keepInput, lastJob, removeApp, spaceOf } from "../src/kept.ts";

const gone = () => Object.assign(new Error("not found"), { name: "NotFoundError" });

// A folder as OPFS has it: names to folders or files; a file is written whole when its stream closes.
class MemoryFolder implements Folder {
  readonly kind = "directory";
  readonly children = new Map<string, MemoryFolder | MemoryFile>();

  getDirectoryHandle(name: string, options?: { create?: boolean }): Promise<Folder> {
    const found = this.children.get(name);

    if (found?.kind === "directory") {
      return Promise.resolve(found);
    }

    if (found !== undefined || options?.create !== true) {
      return Promise.reject(gone());
    }

    const made = new MemoryFolder();
    this.children.set(name, made);

    return Promise.resolve(made);
  }

  getFileHandle(name: string, options?: { create?: boolean }): Promise<Entry> {
    const found = this.children.get(name);

    if (found?.kind === "file") {
      return Promise.resolve(found);
    }

    if (found !== undefined || options?.create !== true) {
      return Promise.reject(gone());
    }

    const made = new MemoryFile(this, name);
    this.children.set(name, made);

    return Promise.resolve(made);
  }

  removeEntry(name: string): Promise<void> {
    return this.children.delete(name) ? Promise.resolve() : Promise.reject(gone());
  }

  async *entries(): AsyncIterable<[string, Folder | Entry]> {
    yield* this.children.entries();
  }

  // Test helpers: a file put at a path, and the paths of every file below.
  put(path: string, data: string | Uint8Array<ArrayBuffer>): void {
    const names = path.split("/");
    const name = names.pop() ?? "";
    let at: MemoryFolder = this;

    for (const part of names) {
      const next = at.children.get(part);
      const folder = next?.kind === "directory" ? next : new MemoryFolder();
      at.children.set(part, folder);
      at = folder;
    }

    const file = new MemoryFile(at, name);
    file.data = new Blob([data]);
    at.children.set(name, file);
  }

  paths(prefix = ""): ReadonlyArray<string> {
    return [...this.children].flatMap(([name, child]) =>
      child.kind === "directory" ? child.paths(`${prefix}${name}/`) : [`${prefix}${name}`],
    );
  }
}

class MemoryFile implements Entry {
  readonly kind = "file";
  data = new Blob([]);

  private readonly folder: MemoryFolder;
  private name: string;

  constructor(folder: MemoryFolder, name: string) {
    this.folder = folder;
    this.name = name;
  }

  getFile(): Promise<Blob> {
    return Promise.resolve(this.data);
  }

  createWritable(): Promise<WritableStream<Blob | BufferSource>> {
    const parts: Array<Blob | BufferSource> = [];

    return Promise.resolve(
      new WritableStream({
        write: (part) => {
          parts.push(part);
        },
        close: () => {
          this.data = new Blob(parts);
        },
      }),
    );
  }

  move = (name: string): Promise<void> => {
    this.folder.children.delete(this.name);
    this.folder.children.set(name, this);
    this.name = name;

    return Promise.resolve();
  };
}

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
  root.put(`${top}/images/tag/0.3.0/drive.json`, drive({ wad: 1000 }));

  return root;
};

const promise = <A>(f: () => Promise<A>) => Effect.promise(f);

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
      yield* promise(() => removeApp(root, "hello32"));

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
      yield* promise(() => keepInput(root, new Blob(["MZ installer"]), "ff00"));

      assert.deepStrictEqual(root.paths(), ["pisco-build/inputs/sha256/ff00"]);
      assert.strictEqual(yield* promise(async () => (await inputKept(root, "ff00"))?.text()), "MZ installer");
      assert.isNull(yield* promise(() => inputKept(root, "0000")));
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
