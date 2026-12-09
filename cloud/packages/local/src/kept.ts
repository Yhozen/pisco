// SPDX-License-Identifier: GPL-2.0-or-later
// What the builder in the page keeps in this origin's OPFS, below pisco-build/ (docs/building-in-the-page.md, BP2 and
// BP5), as the store reads it: the apps built, the space each part takes, the builds, a file dropped. The builder
// writes the rest. Over a folder handle, so the tests give one held in memory.
import { Option, Schema } from "effect";

// The part of the browser's FileSystemDirectoryHandle this uses.
export interface Folder {
  readonly kind: "directory";
  getDirectoryHandle(name: string, options?: { create?: boolean }): Promise<Folder>;
  getFileHandle(name: string, options?: { create?: boolean }): Promise<Entry>;
  removeEntry(name: string, options?: { recursive?: boolean }): Promise<void>;
  entries(): AsyncIterable<[string, Folder | Entry]>;
}

export interface Entry {
  readonly kind: "file";
  getFile(): Promise<Blob>;
  createWritable(): Promise<WritableStream<Blob | BufferSource>>;
  // Chrome, Firefox and Safari 17 have it; TypeScript's DOM library does not.
  move?: (name: string) => Promise<void>;
}

// An app built in this browser, kept as a web server serves it: `version` is the player's that plays it.
export const BuiltApp = Schema.Struct({
  app: Schema.String,
  version: Schema.String,
  // Its files and blobs, those other apps share counted too.
  bytes: Schema.Number,
  // What removing it gives back: the files no other app built here uses.
  own: Schema.Number,
  play: Schema.String,
});

export type BuiltApp = typeof BuiltApp.Type;

// What the builder keeps, in bytes, by part.
export const TabSpace = Schema.Struct({
  apps: Schema.Number,
  compiler: Schema.Number,
  cache: Schema.Number,
  inputs: Schema.Number,
});

export type TabSpace = typeof TabSpace.Type;

// A build the builder wrote down (jobs/<id>.json). "interrupted": it says it runs, and nothing in this browser runs
// it: the tab that ran it was closed or reloaded.
export const TabJobState = Schema.Literals(["running", "interrupted", "done", "failed", "cancelled"]);

export const TabJob = Schema.Struct({ id: Schema.String, app: Schema.String, state: TabJobState });

export type TabJob = typeof TabJob.Type;

const JobFile = Schema.Struct({
  id: Schema.String,
  app: Schema.String,
  state: Schema.String,
  started: Schema.optionalKey(Schema.String),
});

const DriveFile = Schema.Struct({
  entries: Schema.Array(
    Schema.Struct({ sha256: Schema.optionalKey(Schema.String), size: Schema.optionalKey(Schema.Number) }),
  ),
});

const decodeJob = Schema.decodeUnknownOption(Schema.fromJsonString(JobFile));

const decodeDrive = Schema.decodeUnknownOption(Schema.fromJsonString(DriveFile));

// The browser's answer for a name that is not there, or is there as the other kind.
const isGone = Schema.is(Schema.Struct({ name: Schema.Literals(["NotFoundError", "TypeMismatchError"]) }));

// A folder below `top`, or null where there is none (made when `create`).
export const folderAt = async (top: Folder, path: ReadonlyArray<string>, create = false): Promise<Folder | null> => {
  let at = top;

  for (const name of path) {
    try {
      at = await at.getDirectoryHandle(name, { create });
    } catch (error) {
      if (isGone(error)) {
        return null;
      }

      throw error;
    }
  }

  return at;
};

const fileAt = async (top: Folder, path: ReadonlyArray<string>): Promise<Blob | null> => {
  const folder = await folderAt(top, path.slice(0, -1));
  const name = path.at(-1);

  if (folder === null || name === undefined) {
    return null;
  }

  try {
    return await (await folder.getFileHandle(name)).getFile();
  } catch (error) {
    if (isGone(error)) {
      return null;
    }

    throw error;
  }
};

const textAt = async (top: Folder, path: ReadonlyArray<string>): Promise<string | null> => {
  const file = await fileAt(top, path);

  return file === null ? null : file.text();
};

const children = async (folder: Folder | null): Promise<ReadonlyArray<[string, Folder | Entry]>> => {
  const all: Array<[string, Folder | Entry]> = [];

  if (folder !== null) {
    for await (const child of folder.entries()) {
      all.push(child);
    }
  }

  return all;
};

const isFolder = (entry: Folder | Entry): entry is Folder => entry.kind === "directory";

// The bytes of every file below a folder.
const sizeOf = async (folder: Folder | null): Promise<number> => {
  let bytes = 0;

  for (const [, entry] of await children(folder)) {
    bytes += isFolder(entry) ? await sizeOf(entry) : (await entry.getFile()).size;
  }

  return bytes;
};

// The builder's own folder; `create` for the first write of a browser that has none.
export const buildFolder = (root: Folder, create = false) => folderAt(root, ["pisco-build"], create);

// A file written whole: under a name of its own, moved to its name once closed, so a tab closed part way leaves no
// file of that name (opfs.mjs does the same). Where the browser cannot move a file, it is written in place.
export const writeWhole = async (folder: Folder, name: string, data: Blob): Promise<void> => {
  const entry = await folder.getFileHandle(`${name}.writing~`, { create: true });
  const movable = entry.move !== undefined;
  const target = movable ? entry : await folder.getFileHandle(name, { create: true });
  await data.stream().pipeTo(await target.createWritable());

  if (movable && entry.move !== undefined) {
    await folder.removeEntry(name).catch(() => undefined);
    await entry.move(name);
  } else {
    await folder.removeEntry(`${name}.writing~`).catch(() => undefined);
  }
};

// The file dropped, kept by its sha256 where the builder looks for it (inputs/sha256/<hex>), unless it is there.
export const keepInput = async (root: Folder, file: Blob, sha256: string): Promise<void> => {
  const top = await folderAt(root, ["pisco-build", "inputs", "sha256"], true);

  if (top === null) {
    return;
  }

  const kept = await fileAt(top, [sha256]);

  if (kept === null || kept.size !== file.size) {
    await writeWhole(top, sha256, file);
  }
};

export const inputKept = async (root: Folder, sha256: string): Promise<Blob | null> =>
  fileAt(root, ["pisco-build", "inputs", "sha256", sha256]);

// Each image kept: its app, its version, and the files its drive names (by sha256, with their sizes).
const images = async (root: Folder) => {
  const found: Array<{ app: string; version: string; folder: Folder; files: Map<string, number> }> = [];

  for (const [app, byApp] of await children(await folderAt(root, ["pisco-build", "images"]))) {
    if (!isFolder(byApp)) {
      continue;
    }

    for (const [version, folder] of await children(byApp)) {
      // An image is there once its index is: the builder writes it last.
      if (!isFolder(folder) || (await fileAt(folder, ["index.json"])) === null) {
        continue;
      }

      const drive = decodeDrive((await textAt(folder, ["drive.json"])) ?? "");
      const files = new Map<string, number>();

      for (const { sha256, size } of Option.match(drive, { onNone: () => [], onSome: ({ entries }) => entries })) {
        if (sha256 !== undefined) {
          files.set(sha256, size ?? 0);
        }
      }

      found.push({ app, version, folder, files });
    }
  }

  return found;
};

const total = (sizes: Iterable<number>) => Array.from(sizes).reduce((sum, size) => sum + size, 0);

export const playAddress = (app: string, version: string): string =>
  `/play/${encodeURIComponent(version)}/?app=${encodeURIComponent(app)}&from=opfs`;

export const builtApps = async (root: Folder): Promise<ReadonlyArray<BuiltApp>> => {
  const all = await images(root);

  return Promise.all(
    all.map(async ({ app, version, folder, files }) => {
      const others = new Set(
        all.filter((image) => image.folder !== folder).flatMap((image) => [...image.files.keys()]),
      );

      const blobs = await sizeOf(await folderAt(folder, ["blobs"]));

      return {
        app,
        version,
        bytes: blobs + total(files.values()),
        own: blobs + total([...files].flatMap(([sha256, size]) => (others.has(sha256) ? [] : [size]))),
        play: playAddress(app, version),
      };
    }),
  );
};

// An app removed, every version of it: its index first (so the player no longer takes it), then the rest, then each
// file no other image names. A file another image uses stays (BP5: a file removed while an app plays fails it).
export const removeApp = async (root: Folder, app: string): Promise<void> => {
  const all = await images(root);
  const mine = all.filter((image) => image.app === app);
  const others = new Set(all.filter((image) => image.app !== app).flatMap((image) => [...image.files.keys()]));

  for (const { folder } of mine) {
    await folder.removeEntry("index.json").catch(() => undefined);
  }

  const byApp = await folderAt(root, ["pisco-build", "images"]);

  try {
    await byApp?.removeEntry(app, { recursive: true });
  } catch (error) {
    if (!isGone(error)) {
      throw error;
    }
  }

  const files = await folderAt(root, ["pisco-build", "files", "sha256"]);

  for (const sha256 of new Set(mine.flatMap((image) => [...image.files.keys()]))) {
    if (!others.has(sha256)) {
      await files?.removeEntry(sha256).catch(() => undefined);
    }
  }
};

export const spaceOf = async (root: Folder): Promise<TabSpace> => {
  const at = (...path: ReadonlyArray<string>) => folderAt(root, ["pisco-build", ...path]).then(sizeOf);

  return {
    apps: (await at("images")) + (await at("files")),
    compiler: await at("toolchain"),
    cache: await at("cache"),
    inputs: await at("inputs"),
  };
};

// The last build of an app the builder wrote down. `held`: whether a build runs in this browser now (the builder
// holds its Web Lock while it runs).
export const lastJob = async (root: Folder, app: string, held: boolean): Promise<TabJob | null> => {
  const jobs: Array<typeof JobFile.Type> = [];

  for (const [name, entry] of await children(await folderAt(root, ["pisco-build", "jobs"]))) {
    if (isFolder(entry) || !name.endsWith(".json")) {
      continue;
    }

    const job = decodeJob(await (await entry.getFile()).text());
    jobs.push(...Option.toArray(Option.filter(job, (j) => j.app === app)));
  }

  const last = jobs.toSorted((a, b) => (a.started ?? "").localeCompare(b.started ?? "")).at(-1);

  if (last === undefined) {
    return null;
  }

  return Option.getOrNull(
    Option.map(Schema.decodeUnknownOption(TabJobState)(last.state), (state) => ({
      id: last.id,
      app: last.app,
      state: state === "running" && !held ? ("interrupted" as const) : state,
    })),
  );
};

// Whether every part of the builder is kept already (toolchain/<sha256>, of its size): then nothing is fetched.
export const compilerKept = async (
  root: Folder,
  parts: ReadonlyArray<{ readonly sha256: string; readonly size: number }>,
): Promise<boolean> => {
  for (const { sha256, size } of parts) {
    const kept = await fileAt(root, ["pisco-build", "toolchain", sha256]);

    if (kept === null || kept.size !== size) {
      return false;
    }
  }

  return parts.length > 0;
};
