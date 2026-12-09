// SPDX-License-Identifier: GPL-2.0-or-later
// A folder held in memory that answers as the browser's OPFS does (kept.ts's Folder), for the tests.
import type { Entry, Folder } from "../src/kept.ts";

const gone = () => Object.assign(new Error("not found"), { name: "NotFoundError" });

// A folder as OPFS has it: names to folders or files; a file is written whole when its stream closes.
export class MemoryFolder implements Folder {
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
